"""cold_wakes — time the first takes of a thread after a long rest, for the commit of a tree or for two builds (`loop cold-wakes`).

usage: loop cold-wakes [--tree TREE] [--runs N] [--no-build] [--print]
       loop cold-wakes BUILD_DIR [--beside BUILD_DIR] [--runs N]

Tree
    python3 utils/bin/loop cold-wakes
    python3 utils/bin/loop metrics --bench cold-wakes    # the last measurement beside the one of 7 days before

    The first form builds bench_cold_wakes in the build of the preset bench, runs it N times and keeps the rows
    (assay.loop.bench_rows).  It is a step of `loop nightly`, and no landing runs it.  The rows name the commit of HEAD
    and the digest of PROGRAM_SOURCES.  The command keeps no row in these cases, and it prints the table all the same:
      - The tree has a changed file, so no commit holds the measured code.
      - --no-build takes the program that the build holds, and nothing tells the commit of that program.
      - N is less than DEFAULT_RUNS, or the words hold --print.

Two builds
    The second form takes the program of each build as it is, prints the tables and keeps no row.  The two builds take
    turns on the same cores.

Cores
    The runs go on one claim of CORES cores (`loop bench --command`): seven for the threads that sleep and one for the
    memory helper.  A run takes about 13 s, so the eight runs of a build need less than two minutes, and less than
    three with each extra run.
    A landing takes the memory of the host and its caches.  So when a session of the gate starts during the runs, the
    command ends after the present run, and it prints no table and keeps no row.

Turns
    The order is A B B A A B B A, and so on.  So each build has as many first places as the other one, and a slow change
    of the host reaches both.

Dropped runs
    The times follow the frames that the host gives to the program.  Each run tells this by itself: the program counts
    the misses of the data TLB in each wake, and it prints their median beside the least count of pages that hold the
    blocks of the takes.  A page misses one time at least, because its thread slept.  With a good layout of the frames,
    it misses one time, and some misses come from the records of the allocator.  With a bad one, it misses two times.
    So a run with more than MOST_MISSES_OF_PAGE misses for each page measures the host and not the allocator.  It does
    not count, and its build gets one run more at the end, at most MOST_EXTRA_RUNS.
    The bound comes from the pages of the work, and not from the times or the counts of one host.
    The program also takes huge pages first and gives them back, and it prints the share that the host gave as huge
    pages.  The share decides nothing: a run with 55 % was bad, and runs with two thirds were good.

Rows
    Each count of takes has the kinds p90 and p99, in microseconds: the median, the least and the most over the runs
    that count.  The line of a run has the p50 too, but no row keeps it: some threads are faster in both of their wakes,
    and their share changes from run to run (bench/bench_cold_wakes.cpp).  The row fresh-frames has the kind huge, the
    share of the huge pages in percent.  The row data-tlb has the kind misses, the misses for 100 pages of the takes.

Change
    One run of eight can have a p90 twice as long as the other runs, so only the median of a row is compared.  A later
    row is a change only when its median moves by more than 10 %.  For a smaller difference, run the two builds in turns
    (--beside).

Exit status
    0 when each build has each of its runs, 1 when a build has too few runs that count, 2 for wrong words, and 4 when a
    program does not build or fails, the host has no counter of the misses, a landing came or the rows cannot be written.

`guard selftest tests.loop.test_cold_wakes` does the test of the module.
"""

from __future__ import annotations

import argparse
import json
import sys
import threading
from collections.abc import Callable, Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.core import cells as cell_record
from assay.core import git, paths, proc
from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.loop import bench, bench_program, bench_rows, database, heavy
from assay.loop import history as loop_history

NAME = "cold-wakes"
TARGET = "bench_cold_wakes"
# The sources that decide the work and the clock of the program.
PROGRAM_SOURCES = ("bench/bench_cold_wakes.cpp", "bench/bench_alloc_cells_process.h")
PROGRAM = bench_program.BenchProgram(NAME, TARGET, PROGRAM_SOURCES)
# The cores of one claim: seven for the threads that sleep and one for the memory helper.
CORES = 8
DEFAULT_RUNS = 8
# The middle between one miss for each page and two (the dropped runs).
MOST_MISSES_OF_PAGE = 1.5
MOST_EXTRA_RUNS = 4
# A run takes about 13 s, and a loaded host makes the fresh frames slow.
RUN_LIMIT_S = 300.0
# The word with which the command starts itself on the cores of its claim, and the word in front of the commit and the
# digest whose rows it keeps there.  The second one is absent when it keeps none, because a claim takes no empty word.
INSIDE = "--inside-claim"
KEEP = "--keep-rows-of"
NANOSECONDS_OF_MICROSECOND = 1000.0


class WakeError(bench_program.ProgramError):
    """The runs give no values.  The text has the reason."""


@dataclass(frozen=True, slots=True)
class Takes:
    """The times of one count of takes in one run."""

    p50_ns: int
    p90_ns: int
    p99_ns: int


@dataclass(frozen=True, slots=True)
class Run:
    """The values of one run of the program.  tlb_misses is the median over its wakes, and pages has the takes of a wake."""

    threads: int
    huge_percent: int
    pages: int
    tlb_misses: int
    takes: dict[str, Takes]

    @property
    def misses_of_page(self) -> float:
        """Give the misses of the data TLB for each page of the takes."""
        return self.tlb_misses / self.pages

    @property
    def counts(self) -> bool:
        """Tell if the host gave the run a good layout of frames (the dropped runs)."""
        return self.misses_of_page <= MOST_MISSES_OF_PAGE


@dataclass(frozen=True, slots=True)
class Origin:
    """The commit of the measured code, and the digest of the sources of the program.  The commit is "" for no kept row."""

    commit: str = ""
    sources: str = ""


# ── The runs ───────────────────────────────────────────────────────────────


def parse_run(text: str) -> Run:
    """Read the line of JSON that a run prints.  Complexity: linear in the text.

    Args:
        text: The standard output of the program

    Raises:
        WakeError: If the output is no line of this suite, or if it has no count of the misses
    """
    try:
        record = json.loads(text)
        if record["suite"] != NAME:
            raise WakeError(f"the output is of the suite {record['suite']}, and not of {NAME}")
        takes = {
            row["name"]: Takes(int(row["p50_ns"]), int(row["p90_ns"]), int(row["p99_ns"])) for row in record["rows"]
        }
        misses = record["data_tlb_misses"]
        counted = int(misses["samples"])
        run = Run(
            threads=int(record["threads"]),
            huge_percent=int(record["huge_frames_percent"]),
            pages=int(record["pages"]),
            tlb_misses=int(misses["p50"]),
            takes=takes,
        )
    except (ValueError, KeyError, TypeError) as problem:
        raise WakeError(f"the output of the program does not read: {problem!r}") from problem
    if not takes or run.pages < 1:
        raise WakeError("the output of the program has no row or no page")
    if counted == 0:
        raise WakeError(
            "the host gives the program no counter of the misses of the data TLB, so nothing tells which runs count.  "
            "Set kernel.perf_event_paranoid to 2 or less, or run the command on a host with such a counter"
        )
    return run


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
    """Give the line that tells of one run: the p50, the p90 and the p99 of each count of takes."""
    times = ", ".join(
        " ".join([name, *(f"{time / NANOSECONDS_OF_MICROSECOND:.1f}" for time in (one.p50_ns, one.p90_ns, one.p99_ns))])
        for name, one in run.takes.items()
    )
    layout = f"{run.misses_of_page:.2f} TLB misses for a page, {run.huge_percent} % huge frames"
    return f"{program}: {layout}, p50, p90 and p99 in us: {times}{'' if run.counts else ', dropped'}"


def measure(
    programs: Sequence[Path],
    runs: int,
    stop: threading.Event,
    start: Callable[[Path], Run] = run_program,
    tell: Callable[[str], None] = check_report.write_line,
) -> list[list[Run]]:
    """Run the programs in turns, and give the runs that count for each one (the turns, the dropped runs).

    Args:
        programs: The program of each build
        runs: The count of the runs of each build
        stop: The event that a landing sets (the cores)
        start: The function that runs a program one time
        tell: The function that takes one line for each run

    Raises:
        WakeError: If a run fails, or a landing came
    """
    counted: list[list[Run]] = [[] for _ in programs]
    extra = [0] * len(programs)
    turns = order_of_turns(len(programs), runs)
    # A dropped run adds a turn at the end of the list, and the loop comes to it.
    for side in turns:
        found = start(programs[side])
        if stop.is_set():
            raise WakeError("a landing started during the runs, so they do not count.  Run the command again after it")
        tell(line_of(programs[side], found))
        if found.counts:
            counted[side].append(found)
        elif extra[side] < MOST_EXTRA_RUNS:
            extra[side] += 1
            turns.append(side)
    return counted


# ── The rows ───────────────────────────────────────────────────────────────


def summary(runs: Sequence[Run]) -> list[database.BenchRow]:
    """Give the rows of a build over its runs that count (the rows).  Complexity: O(n log n) for the n runs.

    Args:
        runs: The runs that count, at least one
    """
    rows: list[database.BenchRow] = []
    for name in runs[0].takes:
        takes = [run.takes[name] for run in runs]
        for kind, times in (("p90", [one.p90_ns for one in takes]), ("p99", [one.p99_ns for one in takes])):
            rows.append(bench_rows.summed(name, kind, "us", [time / NANOSECONDS_OF_MICROSECOND for time in times]))
    rows.append(bench_rows.summed("fresh-frames", "huge", "percent", [float(run.huge_percent) for run in runs]))
    rows.append(bench_rows.summed("data-tlb", "misses", "percent", [100.0 * run.misses_of_page for run in runs]))
    return rows


def print_rows(program: Path, rows: Sequence[database.BenchRow]) -> None:
    """Print the table of one build."""
    check_report.write_line(f"{program}")
    for row in rows:
        spread = f"({row.least:.1f} to {row.most:.1f}), {row.runs} runs"
        check_report.write_line(f"  {row.name:18} {row.kind:6} {row.median:10.1f} {row.unit:8} {spread}")


def warn(text: str) -> None:
    """Write one line of the command to the standard error."""
    check_report.write_line(f"loop {NAME}: {text}", is_error=True)


def run_in_claim(tree: Path, programs: Sequence[Path], runs: int, origin: Origin, work: Path | None = None) -> int:
    """Measure the programs on the cores of the claim, print their tables, and keep the rows of a named commit.

    Args:
        tree: A tree of the repository whose landings end the runs
        programs: The program of each build.  With a commit, it is one program
        runs: The count of the runs of each build
        origin: The commit whose rows the command keeps, and the digest of the sources
        work: The work directory of the gate, or None for the one of this host

    Raises:
        WakeError: If a run fails, a landing came, or a program changed
        database.DatabaseError: If the rows cannot be written
        OSError: If a program does not read
    """
    moment, stop = loop_history.iso_now(), threading.Event()
    digests = [cell_record.digest_of(program) for program in programs]
    with heavy.gate_watch(tree, stop):
        counted = measure(programs, runs, stop)
    if [cell_record.digest_of(program) for program in programs] != digests:
        raise WakeError("a program changed during the runs, so they do not count.  Run the command again")
    for program, found in zip(programs, counted, strict=True):
        if found:
            print_rows(program, summary(found))
    short = [str(program) for program, found in zip(programs, counted, strict=True) if len(found) < runs]
    for name in short:
        warn(f"the host gave {name} too few runs with a good layout of frames.  Run it again with more free memory.")
    if short:
        return ExitCode.FINDINGS
    if origin.commit:
        rows = summary(counted[0])
        condition = f"a claim of {CORES} cores of loop bench, {counted[0][0].threads} threads"
        bench_rows.keep(NAME, origin.commit, moment, condition, rows, work=work, program=origin.sources)
        check_report.write_line(f"loop {NAME}: {len(rows)} rows of the commit {origin.commit} are kept")
    return ExitCode.OK


# ── The command ────────────────────────────────────────────────────────────


def origin_of_tree(tree: Path, should_build: bool) -> Origin:
    """Build the program of a tree, and give its commit and the digest of its sources (the tree).

    Raises:
        bench_program.ProgramError: If the program does not build, or the tree changed during the build
        git.GitError: If git fails
        proc.ToolFailed: If a step cannot start
    """

    def read() -> Origin:
        """Give what the tree holds now."""
        return Origin(bench_program.clean_commit(tree), bench_program.digest_of_sources(tree, PROGRAM_SOURCES))

    before = read()
    bench_program.built(PROGRAM, tree, should_build, heavy.is_host_step(tree))
    if read() != before:
        raise WakeError(f"the tree {tree} changed during the build.  Run the command again")
    return before


def parse(argv: list[str]) -> argparse.Namespace:
    """Read the words of the command.  Wrong words end the process with the status 2."""
    parser = argparse.ArgumentParser(prog=f"loop {NAME}", description="time the first takes after a long rest")
    parser.add_argument("build", type=Path, nargs="?", metavar="BUILD_DIR", help="print the times of this build")
    parser.add_argument("--beside", type=Path, metavar="BUILD_DIR", help="a second build, in turns with the first one")
    parser.add_argument("--tree", type=Path, default=paths.REPO_ROOT, metavar="TREE", help="the tree to build")
    parser.add_argument("--runs", type=int, default=DEFAULT_RUNS, metavar="N", help="the runs of each build that count")
    parser.add_argument("--no-build", dest="should_build", action="store_false", help="take the program of the build")
    parser.add_argument("--print", dest="should_keep", action="store_false", help="print the rows and keep none")
    parser.add_argument(INSIDE, dest="is_inside", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument(KEEP, dest="origin", nargs=2, default=("", ""), help=argparse.SUPPRESS)
    options = parser.parse_args(argv)
    if options.runs < 1:
        parser.error("--runs is at least 1")
    if options.beside is not None and options.build is None:
        parser.error("--beside needs a first build")
    return options


def words_in_claim(tree: Path, builds: Sequence[Path], runs: int, origin: Origin) -> list[str]:
    """Give the words with which the command starts itself on the cores of its claim.

    Args:
        tree: A tree of the repository whose landings end the runs
        builds: The one or two builds
        runs: The count of the runs of each build
        origin: The commit whose rows the command keeps, or an empty one
    """
    words = [sys.executable, str(paths.LOOP), NAME, str(builds[0]), "--tree", str(tree), "--runs", str(runs)]
    words += ["--beside", str(builds[1])] if len(builds) > 1 else []
    words += [KEEP, origin.commit, origin.sources] if origin.commit else []
    return [*words, INSIDE]


def run_command(options: argparse.Namespace) -> int:
    """Build the program of the tree when the words name no build, take the claim, and measure on its cores.

    Raises:
        bench_program.ProgramError: If a step cannot go on
        database.DatabaseError: If the rows cannot be written
        git.GitError: If git fails
        OSError: If a program does not read
        proc.ToolFailed: If a step cannot start
    """
    builds = [build.resolve() for build in (options.build, options.beside) if build is not None]
    tree, origin = options.tree.resolve(), Origin()
    if not builds:
        found = origin_of_tree(tree, options.should_build)
        if not (options.should_keep and options.should_build and options.runs >= DEFAULT_RUNS):
            check_report.write_line(
                f"loop {NAME}: no row is kept, because the options ask for a part or for a print alone"
            )
        elif not found.commit:
            warn("the tree has a changed file, so no commit holds the measured code and no row is kept")
        else:
            origin = found
        builds = [PROGRAM.path(tree).parents[1]]
    programs = [build / "bench" / TARGET for build in builds]
    for program in programs:
        if not program.is_file():
            warn(f"{program} does not exist.  Build the target {TARGET} first.")
            return ExitCode.USAGE
    if options.is_inside:
        return run_in_claim(tree, programs, options.runs, Origin(*options.origin))
    words = words_in_claim(tree, builds, options.runs, origin)
    return bench.main(["--cores", str(CORES), "--command", "--", *words])


def main(argv: list[str]) -> int:
    """Run `loop cold-wakes` (the docstring of the module gives the forms and the exit status).

    Args:
        argv: The words after `loop cold-wakes`

    Returns:
        The exit status
    """
    options = parse(argv)
    try:
        return run_command(options)
    except (bench_program.ProgramError, database.DatabaseError, git.GitError, proc.ToolFailed, OSError) as problem:
        warn(str(problem))
        return ExitCode.TOOL_FAILED
