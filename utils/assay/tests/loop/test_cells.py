"""The test of the command that measures the cells of a program (assay.loop.cells).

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
import itertools
import json
import os
import signal
import sys
import tempfile
import threading
import time
from collections.abc import Callable, Iterator
from dataclasses import replace
from functools import partial
from pathlib import Path
from unittest import mock

from assay.core import cache_root, jobserver, paths, proc, testing
from assay.core import cells as cell_record
from assay.core import ledger as rule_ledger
from assay.core import meter as cost_meter
from assay.core.exit import ExitCode
from assay.loop import cells, heavy
from assay.readers import elf

# The suite of the planted program, and the rule whose ledger holds the page faults.
SUITE = cell_record.ALLOC
FAULT_RULE = "alloc-work"
# The word of /proc/self/personality of a process with fixed addresses (ADDR_NO_RANDOMIZE of <linux/personality.h>).
FIXED_ADDRESSES = 0x0040000
# The families of the cells of the planted program that end by themselves, each in its own state.
FAMILIES = ("steady", "absent", "short", "skipped", "partly", "failed", "wrong", "mixed")
# The kind of the instructions of one take, and the place of the entry point in the header of an ELF file (e_entry).
TAKE = "work.take-instructions"
ENTRY_AT = 0x18
# A planted program with many cells.  Its list and the line of each cell are files beside it.
SHELL_PROGRAM = """#!/bin/sh
if [ "$1" = --list ]; then exec cat "${0%/*}/list"; fi
exec cat "${0%/*}/${2%%/*}"
"""
# The planted program.  Each run of a cell makes the first free file of the cell beside the program, so runs at the same
# time have different numbers.  Three runs of a cell have the numbers 1 to 3, and the second run of a skip has 4.  The
# families beside, late, crowded and restless give other counts of page faults than 7.  Each of the first three adds 32
# pages of a compaction to the planted counters of the kernel in some runs, and crowded does it in each run.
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
is_first_skip = (family == "short" and run == 1) or (family in ("partly", "mixed") and run in (1, 4))
if family == "skipped" or is_first_skip or (family == "late" and run == 4):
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
work = {"personality": int(Path("/proc/self/personality").read_text(), 16), "faults": 7}
if family == "beside":
    work["faults"] = 130 if run < 4 else 114
if family == "late":
    work["faults"] = 9 if run == 1 else 8
if family in ("crowded", "restless"):
    work["faults"] = 100 + run
if (family == "beside" and run < 4) or (family == "late" and run == 1) or family == "crowded":
    counters = Path(__file__).parent.with_name("vmstat")
    pages = int(counters.read_text().split()[-1])
    counters.write_text(f"nr_free_pages 9\\ncompact_isolated {pages + 32}\\n")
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
    """Give a build directory with a planted program, and a jobserver of `jobs` slots in MAKEFLAGS, for the block.

    The file vmstat of the build takes the place of the counters of the kernel, so no compaction of the host changes a
    case.  The caches are in the build, so no case reads or writes a kept record of the host.
    """
    with tempfile.TemporaryDirectory() as scratch, jobserver.serving(jobs) as server:
        build = Path(scratch)
        (build / "bench").mkdir()
        testing.planted_program(build / "bench", SUITE.program.name, text)
        (build / "vmstat").write_text("nr_free_pages 9\ncompact_isolated 64\n", encoding="ascii")
        with (
            testing.environment_variable(jobserver.VARIABLE, server.makeflags),
            testing.environment_variable(cache_root.ROOT_VARIABLE, str(build / "caches")),
            mock.patch.object(cells, "VMSTAT", build / "vmstat"),
            mock.patch.object(cells, "CALM_S", 0.01),
        ):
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
            found = refusal_of(partial(cells.read_list, build / SUITE.program))
            expect(f"read_list() refuses {name}", message in found)


def state_cases(expect: testing.Expect) -> None:
    """Check that the record tells the three states of a cell and an absent kind from each other (a run)."""
    with planted_build() as build:
        status, text = testing.captured(lambda: cells.main([str(build), "-j", "3"]))
        found = cell_record.read_record(build, SUITE)
        program = cell_record.digest_of(build / SUITE.program)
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
        found = cell_record.read_record(build, SUITE)
    expect(
        "a skipped cell with no failed cell gives the exit code 0 and stays in the record",
        status == ExitCode.OK and found is not None and len(found.values) == len(found.skipped) == 1,
    )


def fault_cases(expect: testing.Expect) -> None:
    """Check that each cell gets three runs with no compaction beside them (the page faults).

    The runs go one after the other, because a run changes the counters of the kernel for each run at its side.
    """
    with planted_build(program_of("steady", "beside", "late", "crowded", "restless")) as build:
        status, text = testing.captured(lambda: cells.main([str(build), "-j", "1"]))
        found = cell_record.read_record(build, SUITE)
    if status != ExitCode.OK or found is None:
        expect(f"cells beside a compaction are measured, and the command says: {text}", False)
        return
    faults = {name.split("/")[0]: kinds[cell_record.FAULTS] for name, kinds in found.values.items()}
    pages = {name.split("/")[0]: kinds[cell_record.COMPACTED] for name, kinds in found.values.items()}
    most = found.runs * (1 + cells.SETTLE_PASSES)
    expect("a cell with no compaction has three runs", faults["steady"] == (7, 7, 7) and pages["steady"] == (0, 0, 0))
    expect(
        "three runs beside a compaction go again also when they agree, and the record holds each run",
        faults["beside"] == (130, 130, 130, 114, 114, 114) and pages["beside"] == (32, 32, 32, 0, 0, 0),
    )
    expect(
        "only the run beside the compaction goes again, and a skip of it takes no value from the cell",
        faults["late"] == (9, 8, 8, 8) and pages["late"] == (32, 0, 0, 0) and not found.skipped,
    )
    expect("a cell with a compaction in each run stops after the last pass", len(faults["crowded"]) == most == 15)
    expect("a cell whose calm runs differ does not run again", faults["restless"] == (101, 102, 103))
    lines = {
        "crowded": "do not stand: 0 of its 0 runs with no compaction beside them give the smallest count of 101, 102",
        "restless": "do not stand: 1 of its 3 runs with no compaction beside them give the smallest count of 101, 102, 103",
    }
    expect(
        "only these two cells get a line with their counts, and the last line gives their number",
        text.count("do not stand: ") == 2
        and all(f"the page faults of {name}/1KiB/1KiB/1t {line}" in text for name, line in lines.items())
        and "0 failed, 2 with page faults that do not stand, in " in text,
    )
    expect(
        "a line for each pass gives the count of its runs",
        [text.count(f" {count} runs go again") for count in (7, 4, 3)] == [1, 1, 2],
    )
    rows = {cell_record.FAULTS: {"beside/1KiB/1KiB/1t": 127.0, "crowded/1KiB/1KiB/1t": 90.0}}
    with (
        planted_build(program_of("beside", "crowded")) as build,
        mock.patch.object(cells, "read_rows", return_value=rows),
    ):
        _, text = testing.captured(lambda: cells.main([str(build), "-j", "1"]))
        found = cell_record.read_record(build, SUITE)
    expect(
        "a cell whose smallest count is in the noise of its row runs no more, and one above it does",
        found is not None
        and found.values["beside/1KiB/1KiB/1t"][cell_record.FAULTS] == (130, 130, 130)
        and len(found.values["crowded/1KiB/1KiB/1t"][cell_record.FAULTS]) == most
        and "0 failed, 1 with page faults that do not stand, in " in text,
    )
    with tempfile.TemporaryDirectory() as scratch:
        root = Path(scratch)
        ledger = rule_ledger.ledger_path(FAULT_RULE, root)
        ledger.parent.mkdir(parents=True)
        head, reason = f"format 1\nrule {FAULT_RULE}\n", "the measure of the landing gate"
        expect("a tree with no ledger gives no row", cells.read_fault_rows(root, SUITE) == {})
        ledger.write_text(f"{head}- | work.faults | 9 | a | {reason}\n- | work.system-calls | 3 | b | {reason}\n")
        expect("a ledger gives the row of the page faults of a cell", cells.read_fault_rows(root, SUITE) == {"a": 9})
        expect("the rows of one suite are no rows of another", cells.read_rows(root, cell_record.DOOR) == {})
        ledger.write_text("no ledger")
        expect("a damaged ledger gives no row", cells.read_fault_rows(root, SUITE) == {})
    counts = iter((1, 2, 3, 3, 4))
    with mock.patch.object(cells, "compacted_pages", lambda: next(counts)), mock.patch.object(cells, "CALM_S", 0.0):
        cells.wait_for_calm()
    expect("the wait ends when the counter stands still", next(counts) == 4)
    endless = itertools.count()
    with (
        mock.patch.object(cells, "compacted_pages", lambda: next(endless)),
        mock.patch.object(cells, "CALM_S", 0.001),
        mock.patch.object(cells, "CALM_LIMIT_S", 0.01),
    ):
        cells.wait_for_calm()
    expect("the wait ends at its limit when the compaction does not end", next(endless) > 1)
    with planted_build() as build:
        (build / "vmstat").write_text("nr_free_pages 9\n", encoding="ascii")
        expect("a kernel with no counter of a compaction gives 0 pages", cells.compacted_pages() == 0)


def kept_cases(expect: testing.Expect) -> None:
    """Check the runs of a known program and of a changed one, and which record the gate keeps (the kept record)."""
    text = program_of("steady", "other")
    values = {"memory.peak": 4096.0, cell_record.FAULTS: 7.0, "work.take-instructions": 28.5}
    rows = {kind: dict.fromkeys(("steady/1KiB/1KiB/1t", "other/1KiB/1KiB/1t"), row) for kind, row in values.items()}
    with planted_build(text) as build, mock.patch.object(cells, "read_rows", return_value=rows):
        program = build / SUITE.program

        def measured(*words: str) -> tuple[cell_record.Cells | None, str, list[int]]:
            """Measure the build with no earlier record, and return the record, the output and the runs of each cell."""
            cell_record.record_path(build, SUITE).unlink(missing_ok=True)
            before = [len(list((build / "bench").glob(f"{family}.*"))) for family in ("steady", "other")]
            _, said = testing.captured(lambda: cells.main([str(build), *words]))
            after = [len(list((build / "bench").glob(f"{family}.*"))) for family in ("steady", "other")]
            started = [new - old for old, new in zip(before, after, strict=True)]
            return cell_record.read_record(build, SUITE), said, started

        first, _, runs = measured()
        expect("a program with no kept record gets three runs of each cell", runs == [3, 3] and first is not None)
        expect("a whole record is kept, with no line", not cells.keep_record(build, paths.REPO_ROOT, SUITE))
        again, said, runs = measured()
        expect("a known program runs no cell, and its record is the same", runs == [0, 0] and again == first)
        expect("one line tells that the program is known", "the program is known" in said)
        _, _, runs = measured("--fresh")
        expect("--fresh reads no kept record", runs == [3, 3])
        change = 'if family == "other":\n    work["take_instructions"] = 40\nline = '
        # The first run of the cell gives a value that differs from the kept one.  Then one run skips, or each run.
        for skips, takes in (("run == LAST + 2", (40, 40, 40)), ("run > LAST + 1", None)):
            last = len(list((build / "bench").glob("other.*")))
            skip = f'if family == "other" and {skips.replace("LAST", str(last))}:\n    sys.exit(77)\n{change}'
            testing.planted_program(build / "bench", program.name, text.replace("\nline = ", f"\n{skip}"))
            found, _, _ = measured()
            expect(
                f"when a run that differs comes first and {skips} skips, the takes are {takes}",
                found is not None
                and found.values.get("other/1KiB/1KiB/1t", {}).get(TAKE) == takes
                and len(found.skipped) == (takes is None),
            )
        testing.planted_program(build / "bench", program.name, text.replace("\nline = ", f"\n{change}"))
        found, said, runs = measured()
        expect(
            "a changed program runs each cell one time, and only a cell that differs runs three times",
            runs == [1, 3] and "1 cells agree with the kept record in one run, and 1 cells do not" in said,
        )
        expect(
            "the record then holds three runs of each cell and the digest of the present program",
            found is not None
            and found.program == cell_record.digest_of(program)
            and found.values["steady/1KiB/1KiB/1t"][TAKE] == (28.5, 28.5, 28.5)
            and found.values["other/1KiB/1KiB/1t"][TAKE] == (40, 40, 40),
        )
        builds = cells.kept_builds(program, paths.REPO_ROOT, SUITE)
        assert builds is not None
        cell_record.record_path(builds[1], SUITE).write_text("damaged", encoding="utf-8")
        _, _, runs = measured()
        expect("a damaged kept record is no kept record", runs == [3, 3])
        with testing.environment_variable(cache_root.ROOT_VARIABLE, "off"):
            _, _, runs = measured()
            expect("with the caches off, each cell gets three runs", runs == [3, 3])
            line = cells.keep_record(build, paths.REPO_ROOT, SUITE)
            expect("with the caches off, no record is kept", "is kept, because the caches are off" in line)


def left_out_cases(expect: testing.Expect) -> None:
    """Check the line of a record that the gate keeps in part or not at all, and the runs after it (the kept record)."""
    reasons = {
        "steady skipped": "no record of the cells is kept, because 0 cells failed and 1 cells skipped",
        "steady failed": "no record of the cells is kept, because 1 cells failed and 0 cells skipped",
        "restless": "no record of the cells is kept, because no cell has values that stand",
    }
    for named, reason in reasons.items():
        with planted_build(program_of(*named.split())) as build:
            testing.captured(partial(cells.main, [str(build), "-j", "1"]))
            line = cells.keep_record(build, paths.REPO_ROOT, SUITE)
            kept = cells.kept_builds(build / SUITE.program, paths.REPO_ROOT, SUITE)
            expect(f"a build with the cells {named} keeps no record: {line}", line == reason)
            expect("the store then holds no record", kept is not None and not any(path.exists() for path in kept))
            cell_record.record_path(build, SUITE).unlink()
            line = cells.keep_record(build, paths.REPO_ROOT, SUITE)
            expect("a build with no record gives a line", line.endswith("is kept, because the build has none"))
    families = ("steady", "restless")
    text = program_of(*families)
    names = [f"{family}/1KiB/1KiB/1t" for family in families]
    values = {"memory.peak": 4096.0, cell_record.FAULTS: 7.0, TAKE: 28.5}
    rows = {kind: dict.fromkeys(names, row) for kind, row in values.items()}
    with planted_build(text) as build, mock.patch.object(cells, "read_rows", return_value=rows):
        testing.captured(lambda: cells.main([str(build), "-j", "1"]))
        line = cells.keep_record(build, paths.REPO_ROOT, SUITE)
        expect(
            f"a cell whose page faults do not stand is left out of the kept record, and a line names it: {line}",
            line == f"the kept record leaves out 1 of 2 cells, because their page faults do not stand: {names[1]}",
        )
        for program, runs in (("the known program", [0, 3]), ("a later program", [1, 3])):
            if program == "a later program":
                testing.planted_program(build / "bench", SUITE.program.name, f"{text}# a later build\n")
            before = [len(list((build / "bench").glob(f"{family}.*"))) for family in families]
            cell_record.record_path(build, SUITE).unlink()
            testing.captured(lambda: cells.main([str(build), "-j", "1"]))
            after = [len(list((build / "bench").glob(f"{family}.*"))) for family in families]
            found = cell_record.read_record(build, SUITE)
            expect(
                f"{program} then runs its cells {runs} times, and its record holds three runs of each cell",
                [new - old for old, new in zip(before, after, strict=True)] == runs
                and found is not None
                and found.program == cell_record.digest_of(build / SUITE.program)
                and [len(found.values[name][TAKE]) for name in names] == [3, 3],
            )


def narrow_loss_cases(expect: testing.Expect) -> None:
    """Check that a cell just past the limit of its row runs more times, and that no real loss goes away (the narrow
    losses).

    The row is 28 instructions, so the limit is 29.056, and a narrow loss is at most 30.114.
    """
    name = "steady/1KiB/1KiB/1t"
    rows = {TAKE: {name: 28.0}}
    all_runs = 3 + cells.NARROW_LOSS_RUNS
    plants = {
        "three high runs by chance, and then the true count": ("30 if run < 4 else 28", all_runs, 28),
        "a program that always needs 30": ("30", all_runs, 30),
        "a program that needs 31, which is past the noise": ("31", 3, 31),
        "a program at the limit": ("29", 3, 29),
    }
    for plant, (take, runs, least) in plants.items():
        text = program_of("steady").replace("\nline = ", f'\nwork["take_instructions"] = {take}\nline = ')
        with planted_build(text) as build, mock.patch.object(cells, "read_rows", return_value=rows):
            _, said = testing.captured(partial(cells.main, [str(build), "-j", "1"]))
            found = cell_record.read_record(build, SUITE)
        takes = found.values[name][TAKE] if found is not None else ()
        expect(f"{plant}: {runs} runs, and the smallest is {least}", len(takes) == runs and min(takes) == least)
        expect(
            f"{plant}: a line tells of the runs only when there are more",
            ("so each runs 9 times more" in said) == (runs > 3),
        )


def two_noise_cases(expect: testing.Expect) -> None:
    """Check that no loss hides in the noise of the kept record and the noise of the rows together (the kept record).

    Each program has 60 cells with a row of 28 instructions and 100 page faults.  The kept record has 19 cells with 29
    instructions, which is no loss.  The program is a shell script, so the runs of 60 cells are short.
    """
    count, less = 60, cell_record.COSTS[TAKE].many - 1
    names = [f"cell-{number}/1KiB/1KiB/1t" for number in range(count)]
    rows = {"memory.peak": dict.fromkeys(names, 4096.0), cell_record.FAULTS: dict.fromkeys(names, 100.0)}
    rows[TAKE] = dict.fromkeys(names, 28.0)

    def kinds_of(take: float, faults: float) -> dict[str, tuple[float, ...]]:
        """Return the values of three equal runs of a cell."""
        runs = {"memory.peak": 4096, cell_record.FAULTS: faults, TAKE: take, cell_record.COMPACTED: 0}
        return {kind: (value,) * 3 for kind, value in runs.items()}

    # The takes and the page faults of the cells in the kept record, the same in the program, and the cells whose take
    # is one or more above the row.
    first, second = [29] * less + [28] * (count - less), [28] * less + [29] * less + [28] * (count - 2 * less)
    both = [max(pair) for pair in zip(first, second, strict=True)]
    usual = [100] * count
    plants = {
        "19 other cells lose one instruction": (first, usual, both, usual),
        "the same 19 cells lose one more": (first, usual, [take + (take > 28) for take in first], usual),
        "a cell passes its row by two times the noise of the page faults": ([28] * count, [104, *usual[1:]],
                                                                            [28] * count, [108, *usual[1:]]),
        "19 other cells lose one instruction, and the first 19 have none": (first, usual, second, usual),
    }  # fmt: skip
    for name, (kept_takes, kept_faults, takes, faults) in plants.items():
        with planted_build() as build, mock.patch.object(cells, "read_rows", return_value=rows):
            lines = [
                json.dumps(
                    {"cell": cell, "memory": {"peak": 4096}, "work": {"faults": fault, "take_instructions": take}}
                )
                for cell, take, fault in zip(names, takes, faults, strict=True)
            ]
            needs = [json.dumps({"cell": cell, "seconds": 1, "bytes": 4096, "threads": 1}) for cell in names]
            program = build / SUITE.program
            program.with_name("list").write_text("\n".join(needs) + "\n", encoding="ascii")
            for number, line in enumerate(lines):
                program.with_name(f"cell-{number}").write_text(line + "\n", encoding="ascii")
            program.write_text(SHELL_PROGRAM, encoding="ascii")
            builds = cells.kept_builds(program, paths.REPO_ROOT, SUITE)
            assert builds is not None
            pairs = zip(names, kept_takes, kept_faults, strict=True)
            kept = {cell: kinds_of(take, fault) for cell, take, fault in pairs}
            builds[1].mkdir(parents=True)
            cell_record.write_record(builds[1], cell_record.Cells("0" * 64, 3, kept), SUITE)
            testing.captured(partial(cells.main, [str(build)]))
            found = cell_record.read_record(build, SUITE)
        true = {cell: kinds_of(take, fault) for cell, take, fault in zip(names, takes, faults, strict=True)}
        # A take of 30 against a row of 28 is a narrow loss, so its cell has more runs with the same values.
        for cell, take in zip(names, takes, strict=True):
            if take == 30:
                true[cell] = {kind: runs[:1] * (3 + cells.NARROW_LOSS_RUNS) for kind, runs in true[cell].items()}
        expect(f"when {name}, the record holds the values of the program", found is not None and found.values == true)


def digest_cases(expect: testing.Expect) -> None:
    """Check that the key of a program holds only what the kernel loads (the kept record)."""
    code = elf.Planted(".text", b"code", flags=elf.SHF_ALLOC | elf.SHF_EXECINSTR)
    plants = {
        "first": [code, elf.Planted(cells.BUILD_ID_SECTION, b"one", flags=elf.SHF_ALLOC), elf.Planted(".debug", b"a")],
        "debug": [code, elf.Planted(cells.BUILD_ID_SECTION, b"two", flags=elf.SHF_ALLOC), elf.Planted(".debug", b"b")],
        "code": [elf.Planted(".text", b"node", flags=elf.SHF_ALLOC | elf.SHF_EXECINSTR)],
        "zeros": [code, elf.Planted(".bss", kind=elf.SHT_NOBITS, flags=elf.SHF_ALLOC, size=64)],
    }
    with tempfile.TemporaryDirectory() as scratch:
        digests = {}
        for name, sections in plants.items():
            (Path(scratch) / name).write_bytes(elf.make_file(sections))
            digests[name] = cells.loaded_digest(Path(scratch) / name)
        expect(
            "other debug information and another build id give the same digest", digests["first"] == digests["debug"]
        )
        expect("other code gives another digest", digests["code"] != digests["first"])
        expect("a section with no bytes in the file counts", digests["zeros"] != digests["first"])
        segments = [elf.make_file([code], segments=[elf.PlantedSegment(1, flags, b"text")]) for flags in (5, 7)]
        entered = segments[0][:ENTRY_AT] + b"\x40" + segments[0][ENTRY_AT + 1 :]
        for number, data in enumerate((*segments, entered)):
            (Path(scratch) / str(number)).write_bytes(data)
        headers = {cells.loaded_digest(Path(scratch) / str(number)) for number in range(3)}
        expect("other flags of a segment and another entry point give another digest", len(headers) == 3)
        (Path(scratch) / "script").write_text("#!/bin/sh\n", encoding="utf-8")
        script = Path(scratch) / "script"
        expect("a file that is no ELF file counts whole", cells.loaded_digest(script) == cell_record.digest_of(script))
    with planted_build(program_of("steady")) as build:
        testing.captured(lambda: cells.main([str(build)]))
        # A program with no section headers, and one whose sections are not loaded.
        named = elf.make_file([elf.Planted(".debug", b"a")])
        bare = bytearray(named)
        bare[elf.SECTION_TABLE_AT : elf.SECTION_TABLE_AT + 8] = bytes(8)
        bare[elf.TABLE_SIZES_AT + 4 : elf.HEADER_SIZE] = bytes(elf.HEADER_SIZE - elf.TABLE_SIZES_AT - 4)
        for name, data in (("no section header", bytes(bare)), ("no loaded section", named)):
            (build / SUITE.program).write_bytes(data)
            line = cells.keep_record(build, paths.REPO_ROOT, SUITE)
            expect(f"a program with {name} keeps no record", "the program has no loaded section" in line)


def loss_cases(expect: testing.Expect) -> None:
    """Check that a second call keeps an exact loss of the same program (an exact loss)."""
    name = "steady/1KiB/1KiB/1t"
    with planted_build(program_of("steady")) as build:
        testing.captured(lambda: cells.main([str(build)]))
        found = cell_record.read_record(build, SUITE)
        assert found is not None
        for program, runs in ((found.program, (4096, 4096, 4096, 8192)), ("0" * 64, (4096, 4096, 4096))):
            kinds = {**found.values[name], "memory.peak": (4096, 8192, 4096)}
            cell_record.write_record(build, replace(found, program=program, values={name: kinds}), SUITE)
            testing.captured(lambda: cells.main([str(build)]))
            again = cell_record.read_record(build, SUITE)
            owner = "the same program" if program == found.program else "another program"
            expect(
                f"after an earlier loss of {owner}, the peaks are {runs}",
                again is not None and again.values[name]["memory.peak"] == runs,
            )


def program_cases(expect: testing.Expect) -> None:
    """Check that a program that changes while its cells run gives no record (the record)."""
    with planted_build(program_of("replaced")) as build:
        status, text = testing.captured(lambda: cells.main([str(build)]))
        expect(
            "a build that replaces the program in the middle gives the exit code 1 and no record",
            status == ExitCode.FINDINGS
            and "changed while its cells ran" in text
            and cell_record.read_record(build, SUITE) is None,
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
            # A signal before the first run would find the command with no handler.
            has_started = testing.wait_for_step(
                (build / "bench" / "brief.1").exists, partial(testing.is_live, running.pid)
            )
            os.kill(running.pid, number)
            status = running.wait().exit
            started, ended = (len(list((build / "bench").glob(f"{name}.*"))) for name in ("brief", "ended"))
            record = cell_record.read_record(build, SUITE)
        expect(
            f"{number.name} ends the command with 130 after its programs, with no other run and no record: "
            f"exit {status}, {started} runs started, {ended} ended",
            has_started and status == 130 and started == ended < runs and record is None,
        )


def call_cases(expect: testing.Expect) -> None:
    """Check the options and the life of an earlier record (the record)."""
    with planted_build() as build:
        cell_record.record_path(build, SUITE).write_text("an earlier record", encoding="utf-8")
        words = [str(build), "--runs", "2", "--cell", "steady/1KiB/1KiB/1t"]
        status, text = testing.captured(lambda: cells.main(words))
        expect("--cell gives the values of the cell and the exit code 0", status == 0 and "memory.peak  4,096" in text)
        expect(
            "--cell does not touch the record",
            cell_record.record_path(build, SUITE).read_text(encoding="utf-8") == "an earlier record",
        )
        for name, extra in {"no such cell": ["--cell", "a"], "no run": ["--runs", "0"], "no job": ["-j", "0"]}.items():
            code, _ = testing.captured(partial(usage_code, [str(build), *extra]))
            expect(f"{name} is a usage error", code == ExitCode.USAGE)
        testing.planted_program(build / "bench", SUITE.program.name, "import sys\nsys.exit(3)\n")
        status, _ = testing.captured(lambda: cells.main([str(build)]))
        expect("a program with no list gives the exit code 1", status == ExitCode.FINDINGS)
        expect("a program with no list leaves no earlier record", cell_record.read_record(build, SUITE) is None)
        (build / SUITE.program).unlink()
        code, text = testing.captured(lambda: usage_code([str(build)]))
        expect("a build with no program is a usage error", code == ExitCode.USAGE and "CRUCIBLE_BENCH=ON" in text)


def suite_cases(expect: testing.Expect) -> None:
    """Check that a second suite has its own program, record, kept record and groups (the suites)."""
    door = cell_record.DOOR
    cell = {"cell": "channel-pop", "family": "channel", "host": "plain", "seconds": 1, "bytes": 1, "threads": 1}
    line = {"cell": "channel-pop", "work": {"call_instructions": 9.5}, "code": {"instructions": 300}}
    text = f"import sys\nprint({json.dumps(cell)!r} if sys.argv[1] == '--list' else {json.dumps(line)!r})\n"
    with planted_build(program_of("steady")) as build:
        words = [str(build), "--suite", door.name]
        code, said = testing.captured(lambda: usage_code(words))
        expect(
            "a build with no program of the suite is a usage error that names this program",
            code == ExitCode.USAGE and f"has no program {(build / door.program).resolve()}" in said,
        )
        testing.planted_program(build / "bench", door.program.name, text)
        status, _ = testing.captured(lambda: cells.main(words))
        found = cell_record.read_record(build, door)
        expect(
            "the suite measures its own program, and the record holds the kinds of its groups",
            status == ExitCode.OK
            and found is not None
            and found.program == cell_record.digest_of(build / door.program)
            and found.values["channel-pop"]
            == {
                "work.call-instructions": (9.5,) * 3,
                "code.instructions": (300,) * 3,
                cell_record.COMPACTED: (0,) * 3,
            },
        )
        expect("a call for one suite writes no record of another", cell_record.read_record(build, SUITE) is None)
        testing.captured(lambda: cells.main([str(build)]))
        lines = [cells.keep_record(build, paths.REPO_ROOT, suite) for suite in cell_record.SUITES]
        for suite in cell_record.SUITES:
            cell_record.record_path(build, suite).unlink()
        _, said = testing.captured(lambda: cells.main(words))
        expect(
            "each suite keeps its own record, also with no page faults",
            lines == ["", ""] and "the program is known" in said and cell_record.read_record(build, door) == found,
        )


def empty_run_cases(expect: testing.Expect) -> None:
    """Check the runs of a cell with one kind when the host takes the counter away (an absent kind)."""
    door, reason = cell_record.DOOR, "the host took the counter away"
    # Each name of a cell gives the runs that hold no value.  Only the cell silent gives no reason for them.
    empty = {"steady": (), "once": (2,), "always": (1, 2, 3), "silent": (2,)}
    text = f"""
import itertools
import json
import sys
from pathlib import Path

EMPTY = {empty!r}
if sys.argv[1] == "--list":
    for name in EMPTY:
        print(json.dumps({{"cell": name, "family": "door", "host": "plain", "seconds": 1, "bytes": 1, "threads": 1}}))
    sys.exit(0)
name = sys.argv[2]
for run in itertools.count(1):
    try:
        Path(__file__).with_name(f"{{name}}.{{run}}").touch(exist_ok=False)
        break
    except FileExistsError:
        continue
is_empty = run in EMPTY[name]
if is_empty and name != "silent":
    print({reason!r}, file=sys.stderr)
print(json.dumps({{"cell": name, "work": {{}} if is_empty else {{"call_instructions": 9.5}}, "code": {{}}}}))
"""
    kind = "work.call-instructions"
    with planted_build(program_of("steady")) as build:
        testing.planted_program(build / "bench", door.program.name, text)
        status, _ = testing.captured(lambda: cells.main([str(build), "--suite", door.name, "-j", "1"]))
        found = cell_record.read_record(build, door)
        assert found is not None
        expect(
            "one empty run of three keeps the two other values and its reason, and the cell does not fail",
            found.values["once"][kind] == (9.5, 9.5) and found.notes["once"] == (reason,),
        )
        expect(
            "a cell with three empty runs is measured with no value, so its row is absent and the owner can remove it",
            cell_record.is_empty(found.values["always"]) and found.notes["always"] == (reason,),
        )
        expect(
            "an empty run with no reason is a failure",
            status == ExitCode.FINDINGS and found.failed == {"silent": "the program gives no value and no reason"},
        )
        cell_record.write_record(build, replace(found, failed={}), door)
        line = cells.keep_record(build, paths.REPO_ROOT, door)
        expect(
            f"the kept record leaves out the cell with no value, so a later call runs it: {line}",
            line == "the kept record leaves out 1 of 3 cells, because no run gives a value: always",
        )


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
            slow = cells.run_cell(build / SUITE.program, cells.Cell("slow/1KiB/1KiB/1t", 1, 4096, 1), SUITE)
        finally:
            cells.LIMIT_FLOOR_S, cells.LIMIT_FACTOR = floor, factor
        expect("a run that passes its limit is a failure", bool(slow.failure) and not slow.values)
        gone = cells.run_cell(build / "gone", cells.Cell("slow/1KiB/1KiB/1t", 1, 4096, 1), SUITE)
        expect("a program that does not start is a failure", bool(gone.failure))
        stop = threading.Event()
        stopper = threading.Timer(0.5, stop.set)
        stopper.start()
        began = time.monotonic()
        ended = cells.run_cell(build / SUITE.program, cells.Cell("slow/1KiB/1KiB/1t", 1, 4096, 1), SUITE, stop)
        stopper.join()
        expect(
            f"a run ends soon after the event of its caller: {ended.failure!r}",
            ended.failure == cells.STOPPED and time.monotonic() - began < cells.LIMIT_FLOOR_S / 2,
        )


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

    def watched(_program: Path, cell: cells.Cell, _suite: cell_record.Suite) -> cells.Outcome:
        """Count the runs, and wait for others beside this one."""
        nonlocal running, most
        with changed:
            running += 1
            most = max(most, running)
            changed.notify_all()
            changed.wait_for(lambda: most >= awaited, wait_s)
            running -= 1
        return cells.Outcome(cell.name, {"memory.peak": 1, cell_record.COMPACTED: 0})

    program = build / SUITE.program
    cell = cells.Cell("steady/1KiB/1KiB/1t", 1, int(0.3 * heavy.BYTES_PER_GB), 1)
    with (
        mock.patch.object(heavy, "available_gb", return_value=available_gb),
        mock.patch.object(cells, "run_cell", watched),
    ):
        cells.measure(program, cell_record.digest_of(program), [cell], 3, 3, {}, SUITE)
    return most


def order_cases(expect: testing.Expect) -> None:
    """Check the order of the cells, the share of the memory, and the lease of a call with no jobserver (the room)."""
    order: list[str] = []

    def noted(_program: Path, cell: cells.Cell, _suite: cell_record.Suite) -> cells.Outcome:
        """Note the name of the cell, and give one value."""
        order.append(cell.name)
        return cells.Outcome(cell.name, {"memory.peak": 1, cell_record.COMPACTED: 0})

    given = [cells.Cell("short", 1, 9, 1), cells.Cell("long", 3, 1, 1), cells.Cell("long-large", 3, 2, 1)]
    with planted_build() as build:
        program = build / SUITE.program
        with mock.patch.object(cells, "run_cell", noted):
            cells.measure(program, cell_record.digest_of(program), given, 2, 1, {}, SUITE)
        expect(
            "the longest cell starts first, and the larger one of two equal cells",
            order == ["long-large", "long-large", "long", "long", "short", "short"],
        )
        expect("two cells above the share of the memory do not run together", most_at_one_time(build, 1.0, 2, 0.2) == 1)
        expect(
            "two cells in the share of the memory run together",
            most_at_one_time(build, 4.0, 2, testing.WAIT_LIMIT_S) >= 2,
        )
    # A scratch directory stands for the tree of the lease, so the case runs no git command on the real tree.
    with (
        tempfile.TemporaryDirectory(prefix="cells-lease-") as tree,
        mock.patch.object(paths, "REPO_ROOT", Path(tree)),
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
        fault_cases,
        kept_cases,
        left_out_cases,
        narrow_loss_cases,
        two_noise_cases,
        digest_cases,
        loss_cases,
        program_cases,
        stop_cases,
        call_cases,
        suite_cases,
        empty_run_cases,
        limit_cases,
        room_cases,
        order_cases,
    ]
    return testing.run("tests.loop.test_cells", argv, groups)
