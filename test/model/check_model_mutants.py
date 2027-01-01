"""Plant one defect at a time in a copy of the model checker, and check that a model test refuses it.

usage: check_model_mutants.py BUILD_DIR SOURCE_ROOT [NUMBER]...

Claim
    The model tests see each defect of MUTANTS.  Each row replaces a text of
    one file of test/model/ in a copy of the directory, builds the runtime or
    the doors from the copy, and runs the model tests against it.  At least
    one test must fail.  The control, with the number 0, changes nothing, and
    each test must pass on it.  A person who changes the checker runs the
    script, because a lost execution of a search gives no other sign: each
    test stays green and proves less.

Command
    The build is the preset tsan with its model tests built:

        python3 utils/bin/loop heavy -j 8 -- python3 test/model/check_model_mutants.py build-tsan .

    The script runs each test and each part of a test.  The 62 rows take less
    than two minutes with 8 workers on the build host (2026-12-31, AMD EPYC
    9655).  A NUMBER runs one row, and the report of a run names the
    number of each row.  No test of a preset runs the script.

Copy
    The text of a row must stand in its file one time.  A row that no longer
    names its place stops the run, and a change of the checker then changes
    the row too.  The copies live below SCRATCH of the build directory, and
    a run removes them.  No file of the tree changes.

Equal program
    One row is marked as equal to the checker: the search also covers the
    thread that it takes.  The search reads the cover of a thread only while
    the thread waits for its turn, and a thread clears its cover before it
    waits.  So each test must pass on this row.  A test that fails shows that
    the reason no longer holds.

Verdict
    Exit 0 when each row holds, and 1 when a mutant passes each test, the
    control or the equal row fails one, a text has no place or a copy does
    not build.  Exit 2 on a usage error.  Complexity: one build and at most
    one run of each model test for each row.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from collections.abc import Sequence
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

MODEL = "test/model"
# The directory of the copies in the build directory (the copy).
SCRATCH = "test/model/model-mutants"
WORKERS = 8
# The most seconds of one test.  A search with no end is a failure too.
TEST_SECONDS = 60
# The options of a command that the build of a copy drops: the plugin, and the files that tell ninja the inputs.
DROPPED = re.compile(r" -fplugin(-arg)?\S+| -Wl,--dependency-file=\S+| -MD -MT \S+ -MF \S+")
# The plugin knows these names, and a compile with no plugin does not.  A mutant can leave a name with no use.
ADDED = " -Wno-attributes -Wno-unknown-pragmas -Wno-error"
SOURCES = ("Runtime", "Doors")


@dataclass(frozen=True, slots=True)
class Mutant:
    """One planted defect: what it does, its file in test/model, the text and its replacement."""

    name: str
    file: str
    text: str
    planted: str
    is_equal: bool = False


MUTANTS = (
    Mutant(
        "an acq_rel operation does not acquire",
        "Knowledge.h",
        "return order == Order::acquire || order == Order::acq_rel || order == Order::seq_cst;",
        "return order == Order::acquire || order == Order::seq_cst;",
    ),
    Mutant(
        "a seq_cst operation does not release",
        "Knowledge.h",
        "return order == Order::release || order == Order::acq_rel || order == Order::seq_cst;",
        "return order == Order::release || order == Order::acq_rel;",
    ),
    Mutant(
        "a read-modify-write does not pass on the knowledge of the message that it read",
        "Memory.h",
        "            join_(passed, messages_.at(before).knowledge);",
        "            static_cast<void>(before);",
    ),
    Mutant(
        "two read-modify-writes read one message",
        "Memory.h",
        "            if (!is_attached_(location, place)\n"
        "                && permits_(thread, location, Rank::before(place), order, ::fixy::some(message)))",
        "            if (permits_(thread, location, Rank::before(place), order, ::fixy::some(message)))",
    ),
    Mutant(
        "a store goes between a read-modify-write and its message",
        "Memory.h",
        "            if (!is_attached_(location, place) "
        "&& permits_(thread, location, Rank::before(place), order, ::fixy::none))",
        "            if (permits_(thread, location, Rank::before(place), order, ::fixy::none))",
    ),
    Mutant("a started thread makes no step of its clock", "Memory.h", "        step_(child);\n", ""),
    Mutant(
        "a release fence keeps no knowledge for a later store",
        "Memory.h",
        "        if (releases(order)) memory.on_release = memory.now;\n",
        "",
    ),
    Mutant(
        "a relaxed load keeps no knowledge for a later fence",
        "Memory.h",
        "        join_(memory.on_acquire, taken);\n",
        "",
    ),
    Mutant(
        "an acquire fence takes no knowledge of the earlier loads",
        "Memory.h",
        "        if (acquires(order)) join_(memory.now, memory.on_acquire);\n",
        "",
    ),
    Mutant(
        "a load gives no clock to the order of the seq_cst operations",
        "Memory.h",
        "                clock.join(messages_.at(message).knowledge.clock);",
        "                static_cast<void>(message);",
    ),
    Mutant(
        "a store goes before a message that its thread knows",
        "Memory.h",
        "place > bound_(thread, location); --place) {\n            if (!is_attached_",
        "place > 1; --place) {\n            if (!is_attached_",
    ),
    Mutant(
        "each seq_cst operation is permitted",
        "SeqCst.h",
        "        if (later == 0) return true;\n        Reached",
        "        if (later == 0 || true) return true;\n        Reached",
    ),
    Mutant(
        "a fence that happens before gives no order",
        "SeqCst.h",
        "            if (events_.at(event).is_fence != 0 && happens_before_(event, clock)) next |= later;\n",
        "",
    ),
    Mutant(
        "an operation that happens before counts as a fence",
        "SeqCst.h",
        "            if (events_.at(event).is_fence != 0 && happens_before_(event, clock)) next |= later;\n",
        "            if (happens_before_(event, clock)) next |= later;\n",
    ),
    Mutant(
        "an event keeps its last access and not its first one",
        "SeqCst.h",
        "if (first == 0 || rank < rank_of_(positions, first))",
        "if (first == 0 || rank_of_(positions, first) < rank)",
    ),
    Mutant(
        "happens-before gives no order of two seq_cst operations",
        "SeqCst.h",
        "return happens_before_(event, clock) || (first != 0 && rank_of_(positions, first) < rank);",
        "return first != 0 && rank_of_(positions, first) < rank;",
    ),
    Mutant(
        "coherence gives no order of two seq_cst operations",
        "SeqCst.h",
        "return happens_before_(event, clock) || (first != 0 && rank_of_(positions, first) < rank);",
        "return happens_before_(event, clock);",
    ),
    Mutant(
        "a fence takes no order from the messages that its thread knows",
        "SeqCst.h",
        "                is_before = first != 0 "
        "&& rank_of_(positions, first) < rank_of_(positions, last_of_(known, location));",
        "                is_before = false && first != 0;",
    ),
    Mutant(
        "a known message does not count as read",
        "SeqCst.h",
        "return access_of_(std::size_t{known.view.newest.at(location)}, true);",
        "return access_of_(std::size_t{known.view.newest.at(location)}, false);",
    ),
    Mutant(
        "a fence gives no order to an access that it happens before",
        "SeqCst.h",
        "                changed.next |= later;\n",
        "",
    ),
    Mutant(
        "a seq_cst operation gives no order to an earlier event",
        "SeqCst.h",
        "            if (is_seq_cst && is_before_(positions, event, location, rank, clock)) "
        "next |= Mask{1} << count_;\n",
        "",
    ),
    Mutant(
        "a read has the rank of its message",
        "SeqCst.h",
        "{ return Rank{3 * position + 2}; }",
        "{ return Rank{3 * position + 1}; }",
    ),
    Mutant(
        "a new message does not open a covered load",
        "Engine.h",
        "            } else if (has_message && other.is_covered) {",
        "            } else if (false && has_message && other.is_covered) {",
    ),
    Mutant(
        "a covered load skips the first new message",
        "Engine.h",
        "                other.first_message = other.covered_messages;",
        "                other.first_message = other.covered_messages + 1;",
    ),
    Mutant(
        "the barrier of the process is in conflict with no operation",
        "Operation.h",
        "    if (first.kind == Kind::barrier || second.kind == Kind::barrier) return true;\n",
        "",
    ),
    Mutant(
        "the barrier of the process takes no turn",
        "Engine.h",
        "            take_turn_(kBarrier);",
        "            count_step_();",
    ),
    Mutant(
        "the barrier of the process opens no covered operation",
        "Engine.h",
        "        settle_(kBarrier, false);\n",
        "",
    ),
    Mutant(
        "the barrier of the process puts no fence into the other threads",
        "Memory.h",
        "            seq_cst_.put_before(first, seq_cst_.count() - 1);\n        }\n        fence(caller",
        "        }\n        fence(caller",
    ),
    Mutant(
        "the search covers the thread that it takes",
        "Engine.h",
        "        cover_(ready.view().prefix_up_to(choice));",
        "        cover_(ready.view().prefix_up_to(choice + 1));",
        is_equal=True,
    ),
    Mutant(
        "the data of the program does not go back before an execution",
        "Engine.h",
        "        saved_.restore();\n        search_.restart();",
        "        search_.restart();",
    ),
    Mutant(
        "a spin goes on with an old message at the end",
        "Engine.h",
        "            if (has_news_(index)) stop_repeat_();\n",
        "",
    ),
    Mutant(
        "a read and then a write do not race",
        "Races.h",
        "return (is_write(first) || is_write(second)) && (is_plain(first) || is_plain(second));",
        "return is_write(first) && (is_plain(first) || is_plain(second));",
    ),
    Mutant(
        "a write and then a read do not race",
        "Races.h",
        "return (is_write(first) || is_write(second)) && (is_plain(first) || is_plain(second));",
        "return is_write(second) && (is_plain(first) || is_plain(second));",
    ),
    Mutant(
        "two atomic operations race",
        "Races.h",
        "return (is_write(first) || is_write(second)) && (is_plain(first) || is_plain(second));",
        "return is_write(first) || is_write(second);",
    ),
    Mutant("a fiber keeps the thread pointer of the last one", "Runtime.cpp", "    wrfsbase %rdx\n", ""),
    Mutant(
        "the thread-local blocks do not go back",
        "Fibers.h",
        "        for (Block const& block : blocks_)\n            copy_bytes(block.first, block.copy, block.size);\n",
        "",
    ),
    Mutant(
        "the statics do not go back",
        "Fibers.h",
        "            segment.rewind();",
        "            static_cast<void>(segment);",
    ),
    Mutant(
        "a later search begins from the statics of the first one",
        "Fibers.h",
        "            segment.keep();",
        "            if (is_first) segment.keep();",
    ),
    Mutant(
        "a block of the heap keeps its old bytes",
        "Storage.h",
        "        fill_bytes(first_(), used_, kPattern);\n        used_ = 0;",
        "        if (used_ == kBytes) fill_bytes(first_(), used_, kPattern);\n        used_ = 0;",
    ),
    Mutant(
        "the heap does not start again at the same address",
        "Storage.h",
        "        fill_bytes(first_(), used_, kPattern);\n        used_ = 0;",
        "        fill_bytes(first_(), used_, kPattern);\n        used_ = used_ == kBytes ? 0 : used_;",
    ),
    Mutant(
        "a released block counts as live",
        "Storage.h",
        "            return block.state;",
        "            return BlockState::live;",
    ),
    Mutant(
        "an access past the end of a block is good",
        "Storage.h",
        "            if (offset_of_(address) + size > block.start + block.size) return BlockState::outside;\n",
        "",
    ),
    Mutant("a second free of a block is good", "Storage.h", " || block.state == BlockState::released)", ")"),
    Mutant(
        "a free does not race",
        "Engine.h",
        "            for (Race const race : races_.release(block, size, current_, memory_.clock_of(current_)))\n"
        '                fail_race_("a free", size, race, site);\n',
        "            static_cast<void>(size);\n",
    ),
    Mutant(
        "a second value of the thread key does not replace the first one",
        "Engine.h",
        "{ hooks_.set(current_, ::fixy::some(hook)); }",
        "{ if (hooks_.at(current_).is_none()) hooks_.set(current_, ::fixy::some(hook)); }",
    ),
    Mutant(
        "an abort of the program ends the checker",
        "Runtime.cpp",
        "::foundation::os::signal_action_of(on_abort_, kFlags, ::foundation::os::SignalMask::empty())",
        "::foundation::os::default_signal_action()",
    ),
    Mutant(
        "a wrong address of the program ends the checker",
        "Runtime.cpp",
        "::foundation::os::signal_action_of(on_fault_, kFlags, ::foundation::os::SignalMask::empty())",
        "::foundation::os::default_signal_action()",
    ),
    Mutant(
        "a read of the counter of the core gives its value",
        "Runtime.cpp",
        " trap_ = set_trap_();",
        " trap_ = ::fixy::none;",
    ),
    Mutant(
        "a system call leaves the execution",
        "Doors.cpp",
        "    if (call != os::Syscall::write) refuse_in_execution(core::enum_name_text(call));\n",
        "    if (false && call != os::Syscall::write) refuse_in_execution(core::enum_name_text(call));\n",
    ),
    Mutant(
        "no call of the C library is refused",
        "Doors.cpp",
        "    if (model::detail::is_running_()) model::detail::refuse_call_(call);\n",
        "    if (false && model::detail::is_running_()) model::detail::refuse_call_(call);\n",
    ),
    Mutant(
        "an atomic operation does not wrap",
        "ProgramMemory.h",
        "    return value & (~std::uint64_t{0} >> (64 - 8 * bytes_of(size)));",
        "    return size == WordSize::one ? value : value;",
    ),
    Mutant(
        "a store of a word writes one byte",
        "ProgramMemory.h",
        "    copy_bytes(address, address_of_object(word), bytes_of(size));",
        "    copy_bytes(address, address_of_object(word), 1);",
    ),
    Mutant(
        "a plain write leaves the atomic cell in the table",
        "Cells.h",
        "        if (left.size() != cells_.size()) cells_ = left;\n",
        "",
    ),
    Mutant(
        "a wake leaves no message for a later sleep",
        "Cells.h",
        "            cell.woken_at = message;\n",
        "            static_cast<void>(message);\n",
    ),
    Mutant(
        "a turn of a spin keeps only its last cell",
        "Engine.h",
        "        thread.loaded |= bit_of_(location);\n",
        "        thread.loaded = bit_of_(location);\n",
    ),
    Mutant(
        "a load ends the mark of a turn that stored",
        "Engine.h",
        "        own.has_stored = own.has_stored || has_stored;\n",
        "        own.has_stored = has_stored;\n",
    ),
    Mutant(
        "a spin takes the pauses that go on at once from a different place",
        "Engine.h",
        "            if (place.pauses != 0 && place.site != site) continue;\n",
        "",
    ),
    Mutant(
        "each part of a search takes the places of the first part",
        "Engine.h",
        "% limits_.part.count == limits_.part.index;",
        "% limits_.part.count == 0;",
    ),
    Mutant(
        "a part of a search also asks for the places of the later preemptions",
        "Engine.h",
        "if (limits_.part.is_whole() || preemptions_ != 0) return true;",
        "if (limits_.part.is_whole()) return true;",
    ),
    Mutant(
        "a part of a search leaves a turn out of the text of the choices",
        "Engine.h",
        "            keep_turn_(ready.view());\n",
        "",
    ),
    Mutant(
        "the search varies a turn that belongs to a different part",
        "Search.h",
        "(choice + 1U));\n        return true;",
        "(choice + 2U));\n        return true;",
    ),
)


def runs_of(part: str) -> tuple[tuple[str, ...], ...]:
    """Return the arguments of each run of one part of a model test, as model_test of CMakeLists.txt gives them.

    Args:
        part: The name of a part, or NAME=COUNT for a part whose search splits into COUNT runs
    """
    name, _, count = part.partition("=")
    if not count:
        return ((name,),)
    return tuple((name, str(index), count) for index in range(int(count)))


class Build:
    """The commands of the runtime, of the doors and of each model test, as the build directory gives them."""

    def __init__(self, directory: Path, root: Path) -> None:
        """Read the names of the model tests, and the commands that make them.

        Raises:
            RuntimeError: If the build directory gives no commands
        """
        from assay.readers import cmake

        self.directory = directory
        self.root = root
        lists = (root / MODEL / "CMakeLists.txt").read_text(encoding="utf-8")
        calls = re.findall(r"^model_test\((\w+)((?: [\w=-]+)*)\)", lists, flags=re.MULTILINE)
        self.tests = tuple(name for name, _ in calls)
        # The words of each run: the program with no argument, and then the runs of each of its parts.
        self.runs = tuple(
            (name, *words)
            for name, parts in calls
            for words in ((), *(run for part in parts.split() for run in runs_of(part)))
        )
        ninja = cmake.cache(directory)["CMAKE_MAKE_PROGRAM"].value
        done = subprocess.run(
            [ninja, "-n", "-C", str(directory), "-t", "commands", *self.tests],
            capture_output=True,
            text=True,
            check=False,
        )
        if done.returncode != 0:
            raise RuntimeError(f"{directory} gives no commands of the model tests:\n{done.stderr[-2000:]}")
        self.lines = done.stdout.splitlines()

    def command(self, output: str) -> str:
        """Return the one command that writes output, with no launcher and no plugin.

        Raises:
            RuntimeError: If the build has no such command, or more than one
        """
        found = [line for line in self.lines if re.search(rf" -o \S*{re.escape(output)}( |$)", line)]
        if len(found) != 1:
            raise RuntimeError(f"{len(found)} commands of {self.directory} write {output}, and not one")
        compiler = re.search(r"\S*/g\+\+\S*", found[0])
        if compiler is None:
            raise RuntimeError(f"the command that writes {output} names no compiler")
        return DROPPED.sub("", found[0][compiler.start() :]).split(" && :")[0] + ADDED

    def script_of(self, source: str, copy: Path) -> str:
        """Return the shell lines that build the runtime or the doors from the sources in copy."""
        lines = []
        if source == "Runtime":
            lines += [self.command("crucible_model.dir/Runtime.cpp.o"), self.command("libcrucible_model.so")]
        else:
            lines += [self.command("crucible_model_program.dir/Doors.cpp.o")]
            lines += [self.command(f"{MODEL}/{test}") for test in self.tests]
        script = ["set -e", f"cd '{self.directory}'"]
        for line in lines:
            line = re.sub(rf"-c \S*{MODEL}/(Runtime|Doors)\.cpp", rf"-c {copy}/\1.cpp", line)
            line = re.sub(rf"\S+/{source}\.cpp\.o", f"{copy}/{source}.cpp.o", line)
            script.append(re.sub(rf"-o {MODEL}/(\S+)", rf"-o {copy}/\1", line))
        return "\n".join(script) + "\n"


def failure_of(build: Build, source: str, copy: Path) -> str | None:
    """Run the model tests on a built copy, and return the first failure, or None when each test passes."""
    environment = os.environ | {"LD_LIBRARY_PATH": str(copy)}
    for test, *part in build.runs:
        program = copy / test if source == "Doors" else build.directory / MODEL / test
        name = " ".join([test, *part])
        try:
            done = subprocess.run(
                [str(program), *part],
                env=environment,
                capture_output=True,
                text=True,
                check=False,
                timeout=TEST_SECONDS,
            )
        except subprocess.TimeoutExpired:
            return f"{name} does not end"
        if done.returncode != 0:
            said = next((line.strip() for line in done.stderr.splitlines() if line.strip()), "")
            return f"{name}: code {done.returncode} {said[:100]}".rstrip()
    return None


def check_row(build: Build, number: int, scratch: Path) -> tuple[bool, str]:
    """Build and run one row, and return if it holds and the line of the report.

    The number 0 is the control, which changes nothing.
    """
    mutant = MUTANTS[number - 1] if number else Mutant("the control", "Engine.h", "", "", is_equal=True)
    copy = scratch / str(number)
    shutil.copytree(build.root / MODEL, copy)
    file = copy / mutant.file
    if mutant.text:
        file.write_text(file.read_text(encoding="utf-8").replace(mutant.text, mutant.planted), encoding="utf-8")
    source = "Doors" if mutant.file == "Doors.cpp" else "Runtime"
    script = copy / "build.sh"
    script.write_text(build.script_of(source, copy), encoding="utf-8")
    built = subprocess.run(["bash", str(script)], capture_output=True, text=True, check=False)
    if built.returncode != 0:
        return False, f"{number:3} {mutant.name}: the copy does not build:\n{built.stderr[-2000:]}"
    failure = failure_of(build, source, copy)
    shutil.rmtree(copy)
    holds = (failure is None) == mutant.is_equal
    return holds, f"{number:3} {'' if holds else 'WRONG: '}{mutant.name}: {failure or 'each test passes'}"


def misplaced(root: Path) -> list[str]:
    """Return a line for each text of a row that does not stand in its file one time (the copy)."""
    lines = []
    for number, mutant in enumerate(MUTANTS, 1):
        count = (root / MODEL / mutant.file).read_text(encoding="utf-8").count(mutant.text)
        if count != 1:
            lines.append(f"{number:3} {mutant.name}: its text stands in {mutant.file} {count} times, and not one time")
    return lines


def main(arguments: Sequence[str]) -> int:
    """Check the chosen rows, or each row and the control, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_model_mutants.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("root", type=Path)
    parser.add_argument("numbers", type=int, nargs="*", choices=range(len(MUTANTS) + 1), metavar="NUMBER")
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    directory, root = options.build.resolve(), options.root.resolve()
    sys.path.insert(0, str(root / "utils"))
    if lines := misplaced(root):
        print("\n".join(lines))
        return 1
    scratch = directory / SCRATCH
    shutil.rmtree(scratch, ignore_errors=True)
    scratch.mkdir(parents=True)
    numbers = options.numbers or range(len(MUTANTS) + 1)
    wrong = 0
    try:
        build = Build(directory, root)
        with ThreadPoolExecutor(WORKERS) as pool:
            for holds, line in pool.map(lambda number: check_row(build, number, scratch), numbers):
                wrong += not holds
                print(line, flush=True)
    except RuntimeError as problem:
        print(f"check_model_mutants: {problem}")
        return 1
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    print(f"check_model_mutants: {len(numbers) - wrong} of {len(numbers)} rows hold")
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
