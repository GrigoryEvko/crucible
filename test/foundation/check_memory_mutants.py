"""Plant one defect at a time in a copy of the memory forms, and check that the harness or the fence check refuses it.

usage: check_memory_mutants.py BUILD_DIR SOURCE_ROOT GROUP

Claim
    The differential harness (test/foundation/memory_harness.h) and the check
    of the store fence (test/shape/check_store_fences.py) see each kind of
    defect of the memory forms.  Each row of MUTANTS plants one defect: it
    replaces a text of foundation/core/MemoryForms.h in a copy of the header,
    compiles the program of its check against the copy, and runs the program.
    The check must refuse the mutant.  The row with no defect, the control,
    must pass each phase.  A weaker harness then fails this test.  A new arm of
    a form adds its row in the same change.

Group
    One test runs the rows of one group, so each test stays below the limit of
    the cost of a test.  The group reads has the rows whose check is in
    READ_CHECKS, the phases of the functions that only read.  The group doors
    has the rows of the phase DOOR_CHECK, which runs the forms of a constant
    count and of a short run.  The group writes has each other row.  So each
    row is in one group (group_of).

Copy
    The text of a row must stand in the header one time, so a row that no
    longer names its arm fails the test.  The copy of each row lives in a
    directory of its own below a temporary directory of the run, which stands
    before the include directory of the tree on the command line.  The run
    removes the temporary directory at its end, so no copy outlives a run and
    no run reads the copy of another.  No file of the tree or of the build
    changes, so the far host of the farm can run the test.

Compile
    A row of a phase compiles test/foundation/memory_mutant_probe.cpp at its
    level, with the command of test_os_memory.cpp in the build, at -O2, with no
    plugin and with no sanitizer.  The program holds the phase of the row and
    no other one, so its compile is short.  The control has one program for
    each phase.  The masked arms of AVX-512BW run only in a build with
    no sanitizer, and the guards and the pages with no access of the harness
    see each defect with no sanitizer too, except one kind.  An aligned load
    of a line that holds a byte of its range and bytes outside it crosses no
    page and changes no result.  Only the guards that AddressSanitizer poisons
    show it, so the rows of this kind keep the sanitizers of the build.  The
    program links with the libraries of the build and with their sanitizers.
    A row whose level the host does not have does not run.

Refusal
    The linker keeps one body of each form that is not inline, so the C
    symbols of a program can run a mutant too, and a program can then end at
    a copy of its own before the harness sees the defect.  So a phase refuses
    a mutant only with a report of the harness.  In the phase that puts
    ranges beside a page with no access, the fault of that page is a refusal
    too.  In a row that keeps the sanitizers, a report of a poisoned byte is
    one.  A program that ends for another reason, such as a fault in a copy of
    its own or an abort with no report of the harness, does not count as a
    refusal.  It fails the test, which prints the exit code and the last text
    of the program.  The fence check gives a verdict only when it finds a store
    past the caches in each probe.  A probe with none, such as one whose form
    GCC keeps behind a call, fails the test too.

Kinds of defect
    The rows stand for these kinds, each in the arms that it names:
      * An overlap that runs in the wrong direction, also in the way that two
        ranges apart take: the long copy
      * A store before the last load of an overlap: the copy of four chunks, the
        copy of a constant count, and the copy that loads ahead, with one block
        less between the two
      * A store that the form drops: the stream loop, the copy down, the copy
        that loads ahead, the long fill, the copy of a constant count and a
        short run of words
      * A unit that is longer than its run: a short run of small elements
      * A word that a compare drops: the equal compare of a constant count
      * A loop that starts one chunk late: the copy up and the long fill
      * A masked access of one byte past the range: the fill and the compare
        at x86-64-v4
      * A load past the range that keeps the result: the compare of 8 to 16
        bytes, and the equality with aligned loads on both sides, before and
        after its range
      * A line or a unit that a compare or an equality drops: the equality with
        aligned loads, the long equality, the compare of five to eight units
        and the long compare
      * A later difference that wins over the first one: the compare of two
        units
      * A store past the caches with no fence after it: the stream arm, the
        fill past the caches and the run of lines
    No row covers these kinds, so the test does not prove that a check sees
    them:
      * A defect of another arm.  No row names the copies of at most two chunks
        and of four to eight chunks, the fills with no mask up to eight
        chunks, and the compares of less than 8 bytes and of three or four
        units.  The harness runs each of them
      * A defect of the arms of x86-64-v2 only, or of aarch64
      * A defect that keeps each byte, such as a wrong stream threshold or a
        slow arm.  No check of the harness sees one.  The way of two ranges
        apart and the pieces of a constant count are such choices, and
        test/layer/checks/foundation/core/MemoryForms.cpp checks both
      * A store more than 64 bytes outside a range.  It lands behind the
        guards, and only a page with no access can show it
      * A defect of the C symbols, of the start step that sets the stream
        threshold, or of the checks of a build with a sanitizer.  Those are
        not in the header, or no row compiles them, and test_os_memory_start
        and test_os_memory_checks run them

Verdict
    Exit 0 when each row holds.  Exit 1 when a check does not refuse a mutant,
    the control does not pass, a text does not stand in the header one time or
    a source does not compile, and 2 on a usage error.  Complexity: one
    compile and one run for each row.
"""

from __future__ import annotations

import argparse
import enum
import os
import signal
import subprocess
import sys
import tempfile
from collections.abc import Sequence
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

HEADER = "foundation/core/MemoryForms.h"
PROGRAM = "test/foundation/test_os_memory.cpp"
# The source of the program of a phase, beside PROGRAM, whose command compiles it (the compile).
PROBE = "memory_mutant_probe.cpp"
FENCES = "test/shape/store_fences.cpp"
# The check of the store fence, beside the phases of the harness.
FENCE_CHECK = "store-fence"
# The groups of the rows, the checks of the rows of the group reads, and the check of the group doors (the group).
READS, WRITES, DOORS = "reads", "writes", "doors"
READ_CHECKS = ("compare", "places", "searches")
DOOR_CHECK = "doors apart"
WORKERS = 8
# The start of each report of the harness, and the phase that puts ranges beside a page with no access (the refusal).
HARNESS_REPORT = "the memory harness at chunks of "
PAGE_PHASE = "fence"
# The report of AddressSanitizer for a byte that the harness poisoned (the refusal).
POISON_REPORT = "AddressSanitizer: use-after-poison"
# The options that leave the fault of a page to the kernel, so its signal ends the program in each build (the refusal).
FAULT_OPTIONS = {name: "handle_segv=0" for name in ("ASAN_OPTIONS", "TSAN_OPTIONS", "UBSAN_OPTIONS")}


class Outcome(enum.Enum):
    """The end of one check on the code of a row (the refusal)."""

    PASSES = "passes the forms"
    REFUSES = "refuses the forms"
    BREAKS = "gives no verdict on the forms"


@dataclass(frozen=True, slots=True)
class Mutant:
    """One planted defect: its name, the check that must refuse it, its level, the text and its replacement.

    A row with keeps_sanitizer compiles with the sanitizers of the build (the compile).
    """

    name: str
    check: str
    level: str
    text: str
    planted: str
    keeps_sanitizer: bool = False


# The loads and the stores of one turn of the copy that loads ahead (copy_up_ahead_).  With the stores first, its loads
# run one block less ahead.  Two ranges apart then keep their bytes, and an overlap of more than one block does not.
AHEAD_LOADS = (
    "        MemoryChunk const ahead_first = load_chunk_(from + offset + lead);\n"
    "        MemoryChunk const ahead_second = load_chunk_(from + offset + lead + width);\n"
    "        MemoryChunk const ahead_third = load_chunk_(from + offset + lead + 2 * width);\n"
    "        MemoryChunk const ahead_fourth = load_chunk_(from + offset + lead + 3 * width);\n"
)
FIRST_STORES = (
    "        store_aligned_chunk_(to + offset, first);\n"
    "        store_aligned_chunk_(to + offset + width, second);\n"
    "        store_aligned_chunk_(to + offset + 2 * width, third);\n"
    "        store_aligned_chunk_(to + offset + 3 * width, fourth);\n"
)

MUTANTS = (
    Mutant(
        "an overlapping long copy runs in the wrong direction",
        "move",
        "x86-64-v3",
        "    CopyWay const overlap_way = target < source ? ",
        "    CopyWay const overlap_way = source < target ? ",
    ),
    Mutant(
        "an overlapping long copy takes the way of two ranges apart",
        "move",
        "x86-64-v3",
        "    copy_in_way_(to, from, size, is_apart ? ",
        "    copy_in_way_(to, from, size, is_apart || target != source ? ",
    ),
    Mutant(
        "the copy that loads ahead loads one block less ahead of its stores",
        "doors apart",
        "x86-64-v3",
        AHEAD_LOADS + FIRST_STORES,
        FIRST_STORES + AHEAD_LOADS,
    ),
    Mutant(
        "the copy that loads ahead drops the last of its two blocks",
        "copy",
        "x86-64-v3",
        "    store_aligned_chunk_(to + offset + block, next_first);\n",
        "    static_cast<void>(next_first);\n",
    ),
    Mutant(
        "a masked fill writes one byte past its range",
        "fill",
        "x86-64-v4",
        "unsigned long long const keep = __builtin_ia32_bzhi_di(~0ULL, size);",
        "unsigned long long const keep = __builtin_ia32_bzhi_di(~0ULL, size + 1);",
    ),
    Mutant(
        "a masked compare reads one byte past its range",
        "compare",
        "x86-64-v4",
        "static_cast<unsigned>(size & 0xFFU));",
        "static_cast<unsigned>((size + 1) & 0xFFU));",
    ),
    Mutant(
        "the equality with aligned loads reads a line that ends past its range",
        "places",
        "x86-64-v4",
        "    while (offset + kEqualTurnBytes + line <= size) {\n",
        "    while (offset + kEqualTurnBytes <= size) {\n",
        keeps_sanitizer=True,
    ),
    Mutant(
        "the equality with aligned loads reads a line that starts before its range",
        "places",
        "x86-64-v4",
        "    std::size_t const start = 2 * kEqualLineBytes - ",
        "    std::size_t const start = kEqualLineBytes - ",
        keeps_sanitizer=True,
    ),
    Mutant(
        "the equality with aligned loads drops the second line of a turn",
        "places",
        "x86-64-v4",
        "                               | (__builtin_shuffle(first, second, places) ^ line_at(left + offset + line))\n",
        "",
    ),
    Mutant(
        "the equality of a long range takes two last units when more are left",
        "places",
        "x86-64-v3",
        "    if (offset < last) {\n",
        "    if (offset + width < last) {\n",
    ),
    Mutant(
        "the compare of five to eight units drops its fourth unit",
        "compare",
        "x86-64-v3",
        "    for (std::size_t at = 0; at < 4 * Width; at += Width) {\n",
        "    for (std::size_t at = 0; at < 3 * Width; at += Width) {\n",
    ),
    Mutant(
        "the compare of a long range takes two last units when more are left",
        "places",
        "x86-64-v3",
        "    if (rest > 2 * width) [[likely]] {\n",
        "    if (rest > 3 * width) [[likely]] {\n",
    ),
    Mutant(
        "the search of a byte drops a last unit that shares bytes with the one before it",
        "searches",
        "x86-64-v3",
        "    return mask == 0 ? size : last + first_place_<Width>(mask);\n",
        "    return mask == 0 || size % Width != 0 ? size : last + first_place_<Width>(mask);\n",
    ),
    Mutant(
        "a turn of the search of a byte skips its fourth unit",
        "searches",
        "x86-64-v3",
        "search_difference_(at + 3 * width, bytes));",
        "search_difference_(at + 2 * width, bytes));",
    ),
    Mutant(
        "a word of a search marks the byte after the wanted one",
        "searches",
        "x86-64",
        "return ~(((word & low_bits) + low_bits) | word | low_bits);",
        "return (word - 0x0101010101010101U) & ~word & ~low_bits;",
    ),
    Mutant(
        "the search of a needle does not compare the bytes between its two ends",
        "searches",
        "x86-64-v3",
        "if (is_needle_at_(text + start, needle, needle_size)) return start;",
        "return start;",
    ),
    Mutant(
        "the search of a needle tests starts past the last one",
        "searches",
        "x86-64-v3",
        "at = at + 2 * Width < starts ? at + Width : starts - Width",
        "at = at + Width",
        keeps_sanitizer=True,
    ),
    Mutant(
        "the stream loop drops the first store of its block",
        "copy",
        "x86-64-v3",
        "            stream_aligned_chunk_(to + offset, first);\n",
        "            static_cast<void>(first);\n",
    ),
    Mutant(
        "the stream arm has no store fence",
        FENCE_CHECK,
        "x86-64-v3",
        "    if constexpr (Stores == LoopStores::past_caches) fence_stores_past_caches_();\n    store_aligned_chunk_(",
        "    store_aligned_chunk_(",
    ),
    Mutant(
        "the aligned chunks at the end leave a gap of one chunk before an aligned end",
        "copy",
        "x86-64-v3",
        "    return ((target + size - 1) & ",
        "    return ((target + size) & ",
    ),
    Mutant(
        "the fill past the caches has no store fence",
        FENCE_CHECK,
        "x86-64-v3",
        "    if constexpr (Stores == LoopStores::past_caches) fence_stores_past_caches_();\n    std::size_t const",
        "    std::size_t const",
    ),
    Mutant(
        "the copy of a constant count drops its last piece",
        "doors apart",
        "x86-64-v3",
        "        ++count;\n    return count;\n",
        "        ++count;\n    return count > 1 ? count - 1 : count;\n",
    ),
    Mutant(
        "the copy of a constant count stores a piece before it loads the last one",
        "doors apart",
        "x86-64-v3",
        "    copy_held_pieces_<Bytes>(to, from, ",
        "    copy_pieces_in_turn_<Bytes>(to, from, ",
    ),
    Mutant(
        "the equal compare of a constant count drops its last word",
        "doors apart",
        "x86-64-v3",
        "        if constexpr (Bytes % width != 0) {\n            difference |=",
        "        if constexpr (Bytes > kEqualConstantBytes) {\n            difference |=",
    ),
    Mutant(
        "a short run of words drops its last word",
        "doors apart",
        "x86-64",
        "    if constexpr (Part > 1 && Least % Part != 0) copy_parts_",
        "    if constexpr (Part > 2 && Least % Part != 0) copy_parts_",
    ),
    Mutant(
        "a short run of small elements takes units that are longer than the run",
        "doors apart",
        "x86-64-v3",
        "        if (size >= Width) {\n            copy_two_<Width>(to, from, size);\n",
        "        if (size >= Width / 2) {\n            copy_two_<Width>(to, from, size);\n",
    ),
    Mutant(
        "the copy down drops the first store of its block",
        "copy",
        "x86-64-v3",
        "        store_aligned_chunk_(to + offset, first);\n        if (offset <= block) break;\n",
        "        static_cast<void>(first);\n        if (offset <= block) break;\n",
    ),
    Mutant(
        "the end of a run of lines has no store fence",
        FENCE_CHECK,
        "x86-64",
        "    __builtin_ia32_sfence();\n",
        "",
    ),
    Mutant(
        "the copy up starts its loop one chunk late",
        "copy",
        "x86-64",
        "    std::size_t offset = width - (address_of_(to) & (width - 1));\n    do {\n",
        "    std::size_t offset = 2 * width - (address_of_(to) & (width - 1));\n    do {\n",
    ),
    Mutant(
        "the long fill starts its loop one chunk late",
        "fill",
        "x86-64",
        "for (std::size_t offset = width - (address_of_(to) & (width - 1)); offset < size - block;",
        "for (std::size_t offset = 2 * width - (address_of_(to) & (width - 1)); offset < size - block;",
    ),
    Mutant(
        "the copy of four chunks stores its first chunk before its last load",
        "move",
        "x86-64",
        "    MemoryChunk const fourth = load_chunk_(from + size - width);\n    store_chunk_(to, first);\n",
        "    store_chunk_(to, first);\n    MemoryChunk const fourth = load_chunk_(from + size - width);\n",
    ),
    Mutant(
        "a fill of more than eight chunks drops the last chunk",
        "fill",
        "x86-64-v3",
        "    store_chunk_(to + size - width, chunk);\n}\n",
        "}\n",
    ),
    Mutant(
        "the compare of two units looks at the tail first",
        "compare",
        "x86-64-v3",
        "    if (head != 0) return masked_difference_(left, right, 0, head);\n"
        "    return masked_difference_(left, right, size - Width, tail);\n",
        "    if (tail != 0) return masked_difference_(left, right, size - Width, tail);\n"
        "    return masked_difference_(left, right, 0, head);\n",
    ),
    Mutant(
        "the compare of 8 to 16 bytes loads a word past the range",
        "fence",
        "x86-64",
        "        std::uint64_t const left_tail = load_unit_<8>(left + size - 8);\n",
        "        std::uint64_t const left_tail = load_unit_<8>(left + size - 7) << 8 | left[size - 8];\n",
    ),
)
# The words of the command of a source that the compile of a row drops: the level, the optimization and the plugin, and
# also the sanitizers in a row that does not keep them (the compile).
DROPPED_PREFIXES = ("-march=", "-mtune=", "-O", "-fplugin")
SANITIZER_PREFIXES = ("-fsanitize", "-fno-sanitize")
DROPPED_WORDS = frozenset({"-DCRUCIBLE_QUARANTINE_ACTIVE"})
SANITIZER_WORD = "-fsanitize="
# The number of each x86-64 level, as the level reader of the host gives it.
LEVEL_NUMBERS = {"x86-64": 1, "x86-64-v2": 2, "x86-64-v3": 3, "x86-64-v4": 4}


@dataclass(frozen=True, slots=True)
class Row:
    """One compile of a check: the copy of the header, the level and the check that runs on the program."""

    label: str
    level: str
    check: str
    header: str
    is_control: bool
    keeps_sanitizer: bool


def command_of(build: Path, source: str):
    """Return the entry of a source in the compile database of the build.

    Raises:
        RuntimeError: If the database holds no command of the source
    """
    from assay.readers import compdb

    entry = next((item for item in compdb.entries(build) if item.file.endswith("/" + source)), None)
    if entry is None:
        raise RuntimeError(f"the compile database of {build} holds no {source}")
    return entry


def phase_words(check: str) -> list[str]:
    """Return the words that give the probe the phase and the kind of forms of a check of the harness (the compile)."""
    phase, _, forms = check.partition(" ")
    return [f"-DCRUCIBLE_MEMORY_PHASE={phase}", f"-DCRUCIBLE_MEMORY_FORMS={forms or 'level'}"]


def compile_row(entry, row: Row, check: str, copies: Path, obj: Path) -> None:
    """Compile the source of a check of a row against the copy of the header of the row, into obj (the compile).

    The source is the probe of the harness for a phase, with the command of PROGRAM, and the source of the entry for
    the check of the store fence.

    Raises:
        RuntimeError: If the source does not compile
    """
    words: list[str] = []
    dropped = DROPPED_PREFIXES if row.keeps_sanitizer else DROPPED_PREFIXES + SANITIZER_PREFIXES
    arguments = entry.argv()
    output = arguments.index("-o") + 1
    include = next(index for index, word in enumerate(arguments) if word.startswith("-I"))
    is_phase = check != FENCE_CHECK
    source = str(Path(entry.file).with_name(PROBE)) if is_phase else entry.file
    for index, word in enumerate(arguments):
        if index == include:
            words += ["-I", str(copies)]
        if index == output:
            words.append(str(obj))
        elif word == entry.file:
            words.append(source)
        elif not word.startswith(dropped) and word not in DROPPED_WORDS:
            words.append(word)
    words += ["-O2", f"-march={row.level}", *(phase_words(check) if is_phase else ())]
    done = subprocess.run(words, cwd=entry.directory, capture_output=True, text=True, check=False)
    if done.returncode != 0:
        raise RuntimeError(f"{row.label}: {source} does not compile:\n{done.stderr[-4000:]}")


def link_program(build: Path, entry, obj: Path, program: Path) -> None:
    """Link the program of the harness with the libraries of the build and their sanitizers.

    The libraries need each other, so they stand in one group.  The program loads the sanitizer libraries of the
    compiler from their folder, because the host can have none, or the ones of a different compiler.

    Raises:
        RuntimeError: If the program does not link
    """
    arguments = entry.argv()
    compiler = next(word for word in arguments if Path(word).name.startswith("g++"))
    sanitizers = [word for word in arguments if word.startswith(SANITIZER_WORD)]
    libraries = [str(build / f"lib{name}.a") for name in ("fixy", "foundation", "foundation_memory")]
    named = subprocess.run([compiler, "-print-file-name=libasan.so"], capture_output=True, text=True, check=True)
    runtime = f"-Wl,-rpath,{Path(named.stdout.strip()).parent}"
    group = ["-Wl,--start-group", *libraries, "-Wl,--end-group"]
    words = [compiler, *sanitizers, str(obj), *group, runtime, "-o", str(program)]
    done = subprocess.run(words, capture_output=True, text=True, check=False)
    if done.returncode != 0:
        raise RuntimeError(f"the program of the harness does not link:\n{done.stderr[-4000:]}")


def outcome_of(build: Path, check: str, obj: Path) -> tuple[Outcome, str]:
    """Return the outcome of a check on its object of a row, and its last text (the refusal).

    The check is a phase of the harness, or the check of the store fence.
    """
    if check == FENCE_CHECK:
        import check_store_fences as fences
        from assay.guard.engines.elf import codegen_shapes as shapes

        codes = shapes.codes_of(shapes.disassembled(obj))
        found = {name: fences.unfenced_ends(codes[fences.NAMESPACE + name]) for name in fences.FENCED}
        unread = [name for name, (stores, _) in found.items() if stores == 0]
        if unread:
            return Outcome.BREAKS, f"{' '.join(unread)} holds no store past the caches, so the check reads nothing"
        open_names = [name for name, (_, ends) in found.items() if ends]
        return (Outcome.REFUSES if open_names else Outcome.PASSES), " ".join(open_names)
    program = obj.with_suffix("")
    link_program(build, command_of(build, PROGRAM), obj, program)
    done = subprocess.run([program], env=os.environ | FAULT_OPTIONS, capture_output=True, text=True, check=False)
    if done.returncode == 0:
        return Outcome.PASSES, ""
    text = f"code {done.returncode}, {done.stderr[-600:].strip()}"
    is_page_fault = check == PAGE_PHASE and done.returncode == -signal.SIGSEGV
    is_refusal = HARNESS_REPORT in done.stderr or POISON_REPORT in done.stderr or is_page_fault
    return (Outcome.REFUSES if is_refusal else Outcome.BREAKS), text


def check_row(build: Path, row: Row, scratch: Path) -> list[str]:
    """Return each problem of a row: a check of a mutant that does not refuse it, or of the control that does not pass."""
    copies = scratch / "include"
    (copies / HEADER).parent.mkdir(parents=True)
    (copies / HEADER).write_text(row.header, encoding="utf-8")
    entry = command_of(build, FENCES if row.check == FENCE_CHECK else PROGRAM)
    obj = scratch / "check.o"
    compile_row(entry, row, row.check, copies, obj)
    expected = Outcome.PASSES if row.is_control else Outcome.REFUSES
    outcome, text = outcome_of(build, row.check, obj)
    if outcome is expected:
        return []
    return [
        f"{row.label}: the check {row.check} {outcome.value}, and it must be the check that {expected.value}. {text}"
    ]


def group_of(check: str) -> str:
    """Return the group of the rows of a check (the group)."""
    if check in READ_CHECKS:
        return READS
    return DOORS if check == DOOR_CHECK else WRITES


def rows_of(header: str, group: str) -> tuple[list[Row], list[str]]:
    """Return the rows of the mutants of a group and of the control of each of their checks, and each text that does not
    stand in the header one time (the group, the copy)."""
    mutants = [mutant for mutant in MUTANTS if group_of(mutant.check) == group]
    problems = [
        f"{mutant.name}: its text stands in {HEADER} {header.count(mutant.text)} times, and not one time"
        for mutant in mutants
        if header.count(mutant.text) != 1
    ]
    rows = [
        Row(
            mutant.name,
            mutant.level,
            mutant.check,
            header.replace(mutant.text, mutant.planted),
            False,
            mutant.keeps_sanitizer,
        )
        for mutant in mutants
    ]
    kinds = dict.fromkeys((mutant.level, mutant.check, mutant.keeps_sanitizer) for mutant in mutants)
    for level, check, keeps_sanitizer in kinds:
        label = f"the control at {level}{' with the sanitizers' if keeps_sanitizer else ''}"
        rows.append(Row(label, level, check, header, True, keeps_sanitizer))
    return rows, problems


def main(arguments: Sequence[str]) -> int:
    """Check each mutant of a group and the control at each level, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_memory_mutants.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("root", type=Path)
    parser.add_argument("group", choices=(READS, WRITES, DOORS))
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    build, root = options.build.resolve(), options.root.resolve()
    sys.path.insert(0, str(root / "utils"))
    sys.path.insert(0, str(root / "test" / "shape"))
    from assay.core import x86level

    rows, problems = rows_of((root / "include" / HEADER).read_text(encoding="utf-8"), options.group)
    host = x86level.host_level(build)
    kept = [row for row in rows if LEVEL_NUMBERS[row.level] <= host]
    try:
        if not problems:
            with tempfile.TemporaryDirectory(prefix="memory-mutants-") as scratch, ThreadPoolExecutor(WORKERS) as pool:
                places = [Path(scratch) / str(number) for number in range(len(kept))]
                found = list(pool.map(lambda row, place: check_row(build, row, place), kept, places))
            problems = [problem for row in found for problem in row]
    except RuntimeError as problem:
        problems = [str(problem)]
    for problem in problems:
        print(f"check_memory_mutants: {problem}")
    if problems:
        return 1
    mutants = sum(not row.is_control for row in kept)
    print(
        f"check_memory_mutants: the harness and the fence check refuse each of {mutants} mutants, and pass the forms. "
        f"{len(rows) - len(kept)} rows need a level that this host does not have."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
