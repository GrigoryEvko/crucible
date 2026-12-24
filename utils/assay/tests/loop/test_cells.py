"""The test of the command that measures the cells of the allocator (assay.loop.cells).

`guard selftest tests.loop.test_cells` runs the test.  Each case writes one
line.  Exit 0 when each case holds, else 1.

The cases run a planted program in the place of bench_alloc_cells.  Each of
its cells ends in a different state: with values, with a skip, with a failure,
with a wrong output, and with a kind that only some runs give.  The record
must tell each state from the others.  The planted program also gives the word
of its personality, which tells that setarch -R started it.  Each run of the
command takes the slots of a jobserver of the test.  The case of the lease
uses a private pool, so no case takes a lease of the pool of the host.
"""

import contextlib
import json
import os
import signal
import sys
import tempfile
import threading
from collections.abc import Callable, Iterator
from functools import partial
from pathlib import Path
from unittest import mock

from assay.core import cells as cell_record
from assay.core import jobserver, paths, proc, testing
from assay.core import meter as cost_meter
from assay.core.exit import ExitCode
from assay.loop import cells, heavy

# The word of /proc/self/personality of a process with fixed addresses (ADDR_NO_RANDOMIZE of <linux/personality.h>).
FIXED_ADDRESSES = 0x0040000
# The families of the cells of the planted program that end by themselves, each in its own state.
FAMILIES = ("steady", "absent", "short", "skipped", "partly", "failed", "wrong", "mixed")
# The planted program.  Each run of a cell makes the first free file of the cell beside the program, so runs at the same
# time have different numbers.  Three runs of a cell have the numbers 1 to 3, and the second run of a skip has 4.
PROGRAM = """
import itertools
import json
import sys
import time
from pathlib import Path


def number_of_run(family):
    for number in itertools.count(1):
        try:
            Path(__file__).with_name(f"{family}.{number}").touch(exist_ok=False)
            return number
        except FileExistsError:
            continue


if sys.argv[1:] == ["--list"]:
    for family in "@FAMILIES@".split():
        print(json.dumps({"cell": f"{family}/1KiB/1KiB/1t", "family": "plant", "host": "plain", "seconds": 1,
                          "bytes": 4096, "threads": 1}))
    sys.exit(0)
assert sys.argv[1] == "--cell" and sys.argv[3:] == ["--counts"]
name = sys.argv[2]
family = name.split("/")[0]
run = number_of_run(family)
if family == "skipped" or (family == "short" and run == 1) or (family in ("partly", "mixed") and run in (1, 4)):
    print("a line before the reason\\nthe host gives no large page", file=sys.stderr)
    sys.exit(77)
if family == "failed" or (family == "mixed" and run == 2):
    print("fatal: the plant fails", file=sys.stderr)
    sys.exit(6)
if family == "slow":
    time.sleep(60)
if family == "brief":
    time.sleep(0.1)
    Path(__file__).with_name(f"ended.{run}").touch()
if family == "replaced" and run == 2:
    present = Path(__file__)
    fresh = present.with_name("fresh")
    fresh.write_text(present.read_text() + "# a later build")
    fresh.chmod(0o755)
    fresh.replace(present)
work = {"personality": int(Path("/proc/self/personality").read_text(), 16)}
if family == "absent" and run == 2:
    print("the host took the counter away", file=sys.stderr)
else:
    work["take_instructions"] = 28.5
line = {"cell": "a/different/cell" if family == "wrong" else name, "memory": {"peak": 4096}, "work": work}
print(json.dumps(line))
"""


def program_of(*families: str) -> str:
    """Return the text of the planted program whose list gives one cell of each family."""
    return PROGRAM.replace("@FAMILIES@", " ".join(families))


@contextlib.contextmanager
def planted_build(text: str = program_of(*FAMILIES), jobs: int = 3) -> Iterator[Path]:
    """Give a build directory with a planted program, and a jobserver of `jobs` slots in MAKEFLAGS, for the block."""
    with tempfile.TemporaryDirectory() as scratch, jobserver.serving(jobs) as server:
        build = Path(scratch)
        (build / "bench").mkdir()
        testing.planted_program(build / "bench", cells.PROGRAM.name, text)
        with testing.environment_variable(jobserver.VARIABLE, server.makeflags):
            yield build


def refusal_of(action: Callable[[], object]) -> str:
    """Return the message of the CellError of an action, or an empty text when the action refuses nothing."""
    try:
        action()
    except cell_record.CellError as problem:
        return str(problem)
    return ""


def list_cases(expect: testing.Expect) -> None:
    """Check that the list gives the needs of each cell, and that a wrong list is refused (the list)."""
    line = json.dumps({"cell": "mix/8MiB/256MiB/1t", "seconds": 2.5, "bytes": 4096, "threads": 0})
    expect("a line of the list gives a cell", cells.parse_cell(line) == cells.Cell("mix/8MiB/256MiB/1t", 2.5, 4096, 1))
    wrong = {
        "a line that is no JSON": "cell",
        "a line with no name": json.dumps({"seconds": 1, "bytes": 1, "threads": 1}),
        "a name with a blank": json.dumps({"cell": "a b", "seconds": 1, "bytes": 1, "threads": 1}),
        "a cell with no bytes": json.dumps({"cell": "a", "seconds": 1, "threads": 1}),
    }
    for name, text in wrong.items():
        expect(f"parse_cell() refuses {name}", bool(refusal_of(partial(cells.parse_cell, text))))
    one = 'import sys\nprint(\'{"cell": "a", "seconds": 1, "bytes": 1, "threads": 1}\')\n'
    programs = {
        "a list with no cell": ("", "gives no cell"),
        "a list with one cell two times": (one + one, "the cell a two times"),
        "a program that fails": ("import sys\nsys.exit('no host')\n", "no host"),
    }
    for name, (text, message) in programs.items():
        with planted_build(text) as build:
            found = refusal_of(partial(cells.read_list, build / cells.PROGRAM))
            expect(f"read_list() refuses {name}", message in found)


def state_cases(expect: testing.Expect) -> None:
    """Check that the record tells the three states of a cell and an absent kind from each other (a run)."""
    with planted_build() as build:
        status, text = testing.captured(lambda: cells.main([str(build), "-j", "3"]))
        found = cell_record.read_record(build)
        program = cell_record.digest_of(build / cells.PROGRAM)
    expect("a failed cell gives the exit code 1", status == ExitCode.FINDINGS)
    expect("a call with a failed cell still writes the record", found is not None)
    if found is None:
        return
    steady, absent, short = (f"{family}/1KiB/1KiB/1t" for family in ("steady", "absent", "short"))
    expect(
        "the record holds the digest of the program and the count of the runs",
        (found.program, found.runs) == (program, 3),
    )
    expect("only a cell with three good runs has values", set(found.values) == {steady, absent, short})
    expect(
        "a run that skips one time runs again, and the cell has each value",
        len(found.values[short]["memory.peak"]) == 3,
    )
    expect(
        "one line names the only cell whose second run gives the values, with the reason of the skip",
        text.count("a second run gave its values") == 1
        and f"{short} skipped one run, and a second run gave its values: the host gives no large page" in text,
    )
    expect("a kind holds one value for each run", found.values[steady]["memory.peak"] == (4096, 4096, 4096))
    expect(
        "setarch -R starts each run",
        all(int(word) & FIXED_ADDRESSES for word in found.values[steady]["work.personality"]),
    )
    expect(
        "a kind that one run leaves out has one value less", len(found.values[absent]["work.take-instructions"]) == 2
    )
    expect(
        "the note of the run gives the reason of the absent kind",
        dict(found.notes) == {absent: ("the host took the counter away",)},
    )
    expect(
        "a run that skips two times makes a skipped cell beside good runs, with the last line of the standard error",
        dict(found.skipped)
        == {f"{family}/1KiB/1KiB/1t": "the host gives no large page" for family in ("skipped", "partly")},
    )
    expect(
        "a failed cell keeps its exit code and its message, and a failure goes before a skip",
        all(
            found.failed.get(name) == "the program ends with 6: fatal: the plant fails"
            for name in ("failed/1KiB/1KiB/1t", "mixed/1KiB/1KiB/1t")
        ),
    )
    expect("an output of a different cell is a failure", "names the cell" in found.failed.get("wrong/1KiB/1KiB/1t", ""))
    expect("the last line counts each state", "3 cells measured with 3 runs each, 2 skipped, 3 failed" in text)
    with planted_build(program_of("steady", "skipped")) as build:
        status, _ = testing.captured(lambda: cells.main([str(build)]))
        found = cell_record.read_record(build)
    expect(
        "a skipped cell with no failed cell gives the exit code 0 and stays in the record",
        status == ExitCode.OK and found is not None and len(found.values) == len(found.skipped) == 1,
    )


def program_cases(expect: testing.Expect) -> None:
    """Check that a program that changes while its cells run gives no record (the record)."""
    with planted_build(program_of("replaced")) as build:
        status, text = testing.captured(lambda: cells.main([str(build)]))
        expect(
            "a build that replaces the program in the middle gives the exit code 1 and no record",
            status == ExitCode.FINDINGS
            and "changed while its cells ran" in text
            and cell_record.read_record(build) is None,
        )


def stop_cases(expect: testing.Expect) -> None:
    """Check that each stop signal ends the command after the running cells, and that no other cell starts (a stop)."""
    runs = 40
    for number in (*heavy.STOP_SIGNALS, signal.SIGINT):
        # The jobs of the pool share one slot, so each other job waits for it when the signal comes.
        with planted_build(program_of("brief"), jobs=1) as build:
            tool = str(paths.REPO_ROOT / "utils" / "bin" / "loop")
            words = [sys.executable, tool, "cells", str(build), "-j", str(runs), "--runs", str(runs)]
            running = proc.start(proc.Command(words, timeout_s=proc.TOOL_S))
            has_started = testing.wait_until((build / "bench" / "brief.1").exists)
            os.kill(running.pid, number)
            status = running.wait().exit
            started, ended = (len(list((build / "bench").glob(f"{name}.*"))) for name in ("brief", "ended"))
            record = cell_record.read_record(build)
        expect(
            f"{number.name} ends the command with 130 after its programs, with no other run and no record: "
            f"exit {status}, {started} runs started, {ended} ended",
            has_started and status == 130 and started == ended < runs and record is None,
        )


def call_cases(expect: testing.Expect) -> None:
    """Check the options and the life of an earlier record (the record)."""
    with planted_build() as build:
        cell_record.record_path(build).write_text("an earlier record", encoding="utf-8")
        words = [str(build), "--runs", "2", "--cell", "steady/1KiB/1KiB/1t"]
        status, text = testing.captured(lambda: cells.main(words))
        expect("--cell gives the values of the cell and the exit code 0", status == 0 and "memory.peak  4,096" in text)
        expect(
            "--cell does not touch the record",
            cell_record.record_path(build).read_text(encoding="utf-8") == "an earlier record",
        )
        for name, extra in {"no such cell": ["--cell", "a"], "no run": ["--runs", "0"], "no job": ["-j", "0"]}.items():
            code, _ = testing.captured(partial(usage_code, [str(build), *extra]))
            expect(f"{name} is a usage error", code == ExitCode.USAGE)
        testing.planted_program(build / "bench", cells.PROGRAM.name, "import sys\nsys.exit(3)\n")
        status, _ = testing.captured(lambda: cells.main([str(build)]))
        expect("a program with no list gives the exit code 1", status == ExitCode.FINDINGS)
        expect("a program with no list leaves no earlier record", cell_record.read_record(build) is None)
        (build / cells.PROGRAM).unlink()
        code, text = testing.captured(lambda: usage_code([str(build)]))
        expect("a build with no program is a usage error", code == ExitCode.USAGE and "CRUCIBLE_BENCH=ON" in text)


def usage_code(words: list[str]) -> int:
    """Return the exit code of a call of the command that ends in its parser of the arguments."""
    try:
        return cells.main(words)
    except SystemExit as end:
        return int(end.code or 0)


def limit_cases(expect: testing.Expect) -> None:
    """Check that a run that passes its time limit is a failure, and that a missing program is one too (a run)."""
    floor, factor = cells.LIMIT_FLOOR_S, cells.LIMIT_FACTOR
    with planted_build() as build:
        cells.LIMIT_FLOOR_S, cells.LIMIT_FACTOR = 1.0, 0.0
        try:
            slow = cells.run_cell(build / cells.PROGRAM, cells.Cell("slow/1KiB/1KiB/1t", 1, 4096, 1))
        finally:
            cells.LIMIT_FLOOR_S, cells.LIMIT_FACTOR = floor, factor
        expect("a run that passes its limit is a failure", bool(slow.failure) and not slow.values)
        gone = cells.run_cell(build / "gone", cells.Cell("slow/1KiB/1KiB/1t", 1, 4096, 1))
        expect("a program that does not start is a failure", bool(gone.failure))


def room_cases(expect: testing.Expect) -> None:
    """Check the memory and the slots that the cells of one moment share (the room)."""
    room = cells.Room(10)
    order: list[str] = []

    def hold(name: str, size: int) -> threading.Thread:
        """Start a thread that takes some bytes, and return it."""

        def body() -> None:
            """Take the bytes, and note the name while the thread holds them."""
            with room.held(size):
                order.append(name)

        thread = threading.Thread(target=body)
        thread.start()
        return thread

    with room.held(6):
        small = hold("fits", 4)
        small.join()
        large = hold("waits", 11)
        large.join(0.1)
        expect("a cell runs beside others while its bytes fit", order == ["fits"])
        expect("a cell larger than the room waits for the empty room", large.is_alive())
    large.join()
    expect("a cell larger than the room then runs alone", order == ["fits", "waits"] and room.free == 10)
    with (
        jobserver.serving(3) as server,
        jobserver.connected(server.path) as client,
        jobserver.valve(server.path) as valve,
    ):
        with cells.held_slots(client, 2):
            expect("a cell with two threads takes two slots", valve.idle() == 1)
            with cells.held_slots(client, 8):
                expect("a cell takes only the slots that are free, and waits for no other one", valve.idle() == 0)
        with cells.held_slots(client, 1):
            expect("each slot comes back, and a cell with one thread takes one", valve.idle() == 2)


def most_at_one_time(build: Path, available_gb: float, awaited: int, wait_s: float) -> int:
    """Return the most runs at one time of a cell of 0.3 GB with three runs and three slots.

    Args:
        build: The planted build
        available_gb: The available memory that the host gives
        awaited: The count of the runs at one time that ends the wait of each run
        wait_s: The longest wait of one run for that count
    """
    changed = threading.Condition()
    running = most = 0

    def watched(_program: Path, cell: cells.Cell) -> cells.Outcome:
        """Count the runs, and wait for others beside this one."""
        nonlocal running, most
        with changed:
            running += 1
            most = max(most, running)
            changed.notify_all()
            changed.wait_for(lambda: most >= awaited, wait_s)
            running -= 1
        return cells.Outcome(cell.name, {"memory.peak": 1})

    program = build / cells.PROGRAM
    cell = cells.Cell("steady/1KiB/1KiB/1t", 1, int(0.3 * heavy.BYTES_PER_GB), 1)
    with (
        mock.patch.object(heavy, "available_gb", return_value=available_gb),
        mock.patch.object(cells, "run_cell", watched),
    ):
        cells.measure(program, cell_record.digest_of(program), [cell], 3, 3)
    return most


def order_cases(expect: testing.Expect) -> None:
    """Check the order of the cells, the share of the memory, and the lease of a call with no jobserver (the room)."""
    order: list[str] = []

    def noted(_program: Path, cell: cells.Cell) -> cells.Outcome:
        """Note the name of the cell, and give one value."""
        order.append(cell.name)
        return cells.Outcome(cell.name, {"memory.peak": 1})

    given = [cells.Cell("short", 1, 9, 1), cells.Cell("long", 3, 1, 1), cells.Cell("long-large", 3, 2, 1)]
    with planted_build() as build:
        program = build / cells.PROGRAM
        with mock.patch.object(cells, "run_cell", noted):
            cells.measure(program, cell_record.digest_of(program), given, 2, 1)
        expect(
            "the longest cell starts first, and the larger one of two equal cells",
            order == ["long-large", "long-large", "long", "long", "short", "short"],
        )
        expect("two cells above the share of the memory do not run together", most_at_one_time(build, 1.0, 2, 0.2) == 1)
        expect(
            "two cells in the share of the memory run together",
            most_at_one_time(build, 4.0, 2, testing.WAIT_LIMIT_S) >= 2,
        )
    with (
        testing.environment_variable(jobserver.VARIABLE, None),
        testing.environment_variable(cost_meter.TEST_JOBSERVER_ENV, None),
        heavy.private_pool(),
    ):
        with (
            mock.patch.object(heavy, "step_leased", wraps=heavy.step_leased) as spy,
            cells.slots_of_host(2) as client,
            cells.held_slots(client, 1),
        ):
            expect("a call with no jobserver takes a lease of the pool", spy.call_args.args[1] == 2)
        with (
            mock.patch.object(heavy, "step_leased", wraps=heavy.step_leased) as spy,
            jobserver.serving(3) as server,
            testing.environment_variable(cost_meter.TEST_JOBSERVER_ENV, server.makeflags),
            cells.slots_of_host(2) as client,
            cells.held_slots(client, 2),
            jobserver.valve(server.path) as valve,
        ):
            expect("a test of ctest takes the slots of its jobserver", not spy.called and valve.idle() == 1)
        with mock.patch.object(heavy, "step_leased", return_value=contextlib.nullcontext()):
            refused = ""
            try:
                with cells.slots_of_host(2):
                    pass
            except jobserver.JobserverError as problem:
                refused = str(problem)
            expect("a pool with no lease is an error", "gives no lease" in refused)


def main(argv: list[str]) -> int:
    """Run the cases (assay.core.testing)."""
    groups = [
        list_cases,
        state_cases,
        program_cases,
        stop_cases,
        call_cases,
        limit_cases,
        room_cases,
        order_cases,
    ]
    return testing.run("tests.loop.test_cells", argv, groups)
