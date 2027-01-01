"""cold_wakes — time the first takes of a thread after a long rest, in one build or in two builds in turns (`loop cold-wakes`).

Usage
    loop cold-wakes BUILD_DIR [--beside BUILD_DIR] [--runs N]

    The command runs bench_cold_wakes of the build N times on one claim of CORES reserved cores (`loop bench
    --command`).  With --beside, it runs the program of a second build too, and the two builds take turns on the same
    cores.  A run takes about a minute, so the eight runs of two builds need a quarter of an hour.  The nightly entry is
    the place for it, and no landing runs it.

Turns
    The order is A B B A A B B A, and so on.  So each build has as many first places as the other one, and a slow change
    of the host reaches both.

Dropped runs
    The program first takes 12,000 MiB in huge pages and gives them back, and it prints the share that the host gave as
    huge pages.  A run with less than LEAST_HUGE_PERCENT measures the free memory of the host and not the allocator, so
    it does not count, and its build gets one run more at the end, at most MOST_EXTRA_RUNS.
    The share does not find each slow run.  Runs with two thirds were as fast as the others, and a run with more than
    nine tenths was three times as slow.  So each number is the median over the runs, and its range stands beside it.

Rows
    summary() gives one Row for each number of a build: the name of the takes, the kind (p50, p99, samples or
    huge-frames), the unit, the median, the least and the most value over the runs that count, and the count of these
    runs.  A time is in microseconds.

Exit status
    0 when each build has each of its runs, 1 when a run failed or a build has too few runs that count, and 2 for wrong
    words.
"""

from __future__ import annotations

import argparse
import json
import statistics
import sys
from collections.abc import Callable, Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.core import paths, proc

# The cores of one claim: seven for the threads that sleep and one for the memory helper.
CORES = 8
DEFAULT_RUNS = 8
LEAST_HUGE_PERCENT = 50
MOST_EXTRA_RUNS = 4
# A run takes about a minute, and a loaded host makes the fresh frames slow.
RUN_LIMIT_S = 300.0
SUITE = "cold-wakes"
PROGRAM = Path("bench") / "bench_cold_wakes"
# The word with which the command starts itself on the cores of its claim.
INSIDE = "--inside-claim"
NANOSECONDS_OF_MICROSECOND = 1000.0


class WakeError(Exception):
    """A run that gives no values, with the reason."""


@dataclass(frozen=True, slots=True)
class Takes:
    """The times of one count of takes in one run."""

    samples: int
    p50_ns: int
    p99_ns: int


@dataclass(frozen=True, slots=True)
class Run:
    """The values of one run of the program."""

    huge_percent: int
    takes: dict[str, Takes]

    @property
    def counts(self) -> bool:
        """Tell if the host gave the run enough whole blocks of frames (the dropped runs)."""
        return self.huge_percent >= LEAST_HUGE_PERCENT


@dataclass(frozen=True, slots=True)
class Row:
    """One number of a build over its runs (the rows)."""

    name: str
    kind: str
    unit: str
    median: float
    least: float
    most: float
    runs: int


def parse_run(text: str) -> Run:
    """Read the line of JSON that a run prints.  Complexity: linear in the text.

    Args:
        text: The standard output of the program

    Raises:
        WakeError: If the output is no line of this suite
    """
    try:
        record = json.loads(text)
        if record["suite"] != SUITE:
            raise WakeError(f"the output is of the suite {record['suite']}, and not of {SUITE}")
        takes = {
            row["name"]: Takes(int(row["samples"]), int(row["p50_ns"]), int(row["p99_ns"])) for row in record["rows"]
        }
        percent = int(record["huge_frames_percent"])
    except (ValueError, KeyError, TypeError) as problem:
        raise WakeError(f"the output of the program does not read: {problem!r}") from problem
    if not takes:
        raise WakeError("the output of the program has no row")
    return Run(percent, takes)


def run_program(program: Path) -> Run:
    """Run the program one time, and give its values.

    Raises:
        WakeError: If the program fails, or if its output does not read
    """
    try:
        done = proc.run(proc.Command([str(program)], timeout_s=RUN_LIMIT_S))
    except proc.ToolFailed as problem:
        raise WakeError(str(problem)) from problem
    if done.exit != 0:
        raise WakeError(f"{program} ends with {done.exit}: {done.err.strip() or 'no reason'}")
    return parse_run(done.out)


def order_of_turns(builds: int, runs: int) -> list[int]:
    """Give the number of the build of each run (the turns).  Complexity: linear in the runs.

    Args:
        builds: The count of the builds, 1 or 2
        runs: The count of the runs of each build
    """
    turns: list[int] = []
    for run in range(runs):
        pair = list(range(builds))
        turns.extend(pair if run % 2 == 0 else reversed(pair))
    return turns


def line_of(program: Path, run: Run) -> str:
    """Give the line that tells of one run."""
    times = ", ".join(f"{name} {takes.p50_ns / NANOSECONDS_OF_MICROSECOND:.1f}" for name, takes in run.takes.items())
    return f"{program}: {run.huge_percent} % huge frames, p50 in us: {times}{'' if run.counts else ', dropped'}"


def measure(
    programs: Sequence[Path], runs: int, start: Callable[[Path], Run] = run_program, tell: Callable[[str], None] = print
) -> list[list[Run]]:
    """Run the programs in turns, and give the runs that count for each one (the turns, the dropped runs).

    Args:
        programs: The program of each build
        runs: The count of the runs of each build
        start: The function that runs a program one time
        tell: The function that takes one line for each run

    Raises:
        WakeError: If a run fails
    """
    counted: list[list[Run]] = [[] for _ in programs]
    extra = [0] * len(programs)
    turns = order_of_turns(len(programs), runs)
    # A dropped run adds a turn at the end of the list, and the loop comes to it.
    for side in turns:
        found = start(programs[side])
        tell(line_of(programs[side], found))
        if found.counts:
            counted[side].append(found)
        elif extra[side] < MOST_EXTRA_RUNS:
            extra[side] += 1
            turns.append(side)
    return counted


def row_of(name: str, kind: str, unit: str, values: Sequence[float]) -> Row:
    """Give the row of one number over the runs.  Complexity: O(n log n) for the n runs."""
    return Row(name, kind, unit, statistics.median(values), min(values), max(values), len(values))


def summary(runs: Sequence[Run]) -> list[Row]:
    """Give the rows of a build over its runs that count (the rows).  Complexity: O(n log n) for the n runs.

    Args:
        runs: The runs that count, at least one
    """
    rows: list[Row] = []
    for name in runs[0].takes:
        takes = [run.takes[name] for run in runs]
        rows.append(row_of(name, "p50", "us", [one.p50_ns / NANOSECONDS_OF_MICROSECOND for one in takes]))
        rows.append(row_of(name, "p99", "us", [one.p99_ns / NANOSECONDS_OF_MICROSECOND for one in takes]))
        rows.append(row_of(name, "samples", "count", [float(one.samples) for one in takes]))
        rows.append(row_of(name, "huge-frames", "percent", [float(run.huge_percent) for run in runs]))
    return rows


def print_rows(program: Path, rows: Sequence[Row]) -> None:
    """Print the table of one build."""
    print(f"{program}")
    for row in rows:
        spread = f"({row.least:.1f} to {row.most:.1f}), {row.runs} runs"
        print(f"  {row.name:18} {row.kind:12} {row.median:10.1f} {row.unit:8} {spread}")


def warn(text: str) -> None:
    """Write one line of the command to the standard error."""
    print(f"loop cold-wakes: {text}", file=sys.stderr)


def run_in_claim(programs: Sequence[Path], runs: int) -> int:
    """Measure the programs on the cores of the claim, and print their tables."""
    try:
        counted = measure(programs, runs)
    except WakeError as problem:
        warn(str(problem))
        return 1
    for program, found in zip(programs, counted, strict=True):
        if found:
            print_rows(program, summary(found))
    short = [str(program) for program, found in zip(programs, counted, strict=True) if len(found) < runs]
    for program in short:
        warn(f"the host gave {program} too few runs with whole blocks of frames.  Run it again with more free memory.")
    return 1 if short else 0


def parse(argv: list[str]) -> argparse.Namespace:
    """Read the words of the command.  Wrong words end the process with the status 2."""
    parser = argparse.ArgumentParser(prog="loop cold-wakes", description="time the first takes after a long rest")
    parser.add_argument("build", type=Path, metavar="BUILD_DIR", help="a build with the benches")
    parser.add_argument("--beside", type=Path, metavar="BUILD_DIR", help="a second build, in turns with the first one")
    parser.add_argument("--runs", type=int, default=DEFAULT_RUNS, metavar="N", help="the runs of each build that count")
    parser.add_argument(INSIDE, action="store_true", dest="is_inside", help=argparse.SUPPRESS)
    options = parser.parse_args(argv)
    if options.runs < 1:
        parser.error("--runs is at least 1")
    return options


def main(argv: list[str]) -> int:
    """Run `loop cold-wakes`: take the claim, and then measure on its cores.

    Args:
        argv: The words after `loop cold-wakes`

    Returns:
        The exit status
    """
    options = parse(argv)
    programs = [build.resolve() / PROGRAM for build in (options.build, options.beside) if build is not None]
    for program in programs:
        if not program.is_file():
            warn(f"{program} does not exist.  Build the target {PROGRAM.name} first.")
            return 2
    if options.is_inside:
        return run_in_claim(programs, options.runs)
    # The bench command has the claim of the cores, and its import is not cheap.
    from assay.loop import bench

    command = [sys.executable, str(paths.LOOP), "cold-wakes", *argv, INSIDE]
    return bench.main(["--cores", str(CORES), "--command", "--", *command])
