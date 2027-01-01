"""loop beside — measure the memory of a program with the allocator of the base beside four other allocators.

usage: loop beside [--tree TREE] [--commit REVISION] [--runs N] [-j N] [--wait SECONDS] [--cell NAME]... [--no-build]
                   [--print]

Once a week
    python3 utils/bin/loop beside                  # in the main work tree of the host that lands, see Time
    python3 utils/bin/loop metrics --bench beside  # the last measurement beside the one of 7 days before

    The first command builds the program in the build of the preset bench, runs each cell some times and keeps the
    rows.  The second landing of the host after it carries them into test/metrics (assay.loop.bench_rows).  No clock
    starts the command.  It is also a step of `loop nightly`.

Measurement
    bench/bench_alloc_memory.cpp gives the cells and their values: what a program holds while its blocks live and at
    its most, and what it still holds at some seconds after it gave all its blocks back.  The allocators are ours with
    and without its memory helper, mimalloc, jemalloc with and without its background threads, snmalloc and the C
    library, each with the settings that it has with no word from its user.  A build that lacks one of them is refused,
    because its rows would have a gap.

Rows
    Each cell gives these kinds, as the median, the least and the most of its runs:
      live          bytes     the live blocks
      full          bytes     the memory while they live, at the end of a churn
      peak          bytes     the most memory at any time up to the last free
      extra         percent   the part of peak above live, of live
      full-huge     percent   the part of full in huge pages
      full-offered  percent   the part of full that the allocator offered to the kernel, as in offered-30s
      held-0s, held-1s, held-5s and held-30s
                    bytes     the memory so many seconds after the last free
      offered-30s   bytes     the part of held-30s that the allocator offered to the kernel with MADV_FREE.  The kernel
                              takes it when the host needs memory
      fresh-huge    percent   the part of the fresh frames before the run that came in huge pages

Host
    No value is a time, so the cells take no reserved core, and CELLS_AT_ONE_TIME of them run side by side.  But the
    seconds after a free are real ones, and a busy host moves the first of them.  So the command holds the whole host:
      - It takes a quiet window (quiet_window() of assay.loop.heavy), for which it waits at most the time of --wait.
      - A step of `loop nightly` has the host already (is_host_step() there), and then it takes no window.
      - Inside of `loop heavy`, whose lease shares the host, it refuses to begin.

    A landing goes first.  When a session of the gate starts during the runs, the command ends the cells in about a
    second, keeps no row and exits with an error (gate_watch() there).  Else the landing would wait for the last cell.
    A signal ends the cells in the same way.  Each cell has a process group of its own, so the end of the command alone
    would leave them running.

Time
    With the preset numbers a measurement takes about 8 minutes, after the build.  Most of it is the sleep up to the
    last reading of 30 s.

Commit
    The rows name the whole commit of HEAD of the tree.  A tree with a changed file gets no kept row, because no commit
    holds the measured code.  A tree whose commit changes during the build, for example because of a landing, is refused.
    So is a program that changes between the build and the last run, because a second build in the same directory can
    replace it.

    With --commit, the rows name a different commit, so the program can measure the code of a commit from before the
    program.  That commit must have the same CODE_PATHS as HEAD: the code, its flags and the references.  BENCH_BUILD
    can only have more lines, because the earlier commit lacks the target of the program.

    The rows also hold the digest of PROGRAM_SOURCES.  A changed cell changes the numbers as a changed allocator does,
    and the compare says when two measurements have different digests.

Options
    --tree TREE        measure the code of this work tree.  Preset: the tree of the command
    --commit REVISION  name this commit in the rows
    --runs N           the runs of each cell.  Preset: RUNS.  A measurement of fewer runs is printed and not kept
    -j N               the cells at one time.  Preset: CELLS_AT_ONE_TIME
    --wait SECONDS     the longest wait for the quiet window.  Preset: WAIT_S
    --cell NAME        only this cell.  Such a measurement is printed and not kept
    --no-build         take the program that the build holds.  Such a measurement is printed and not kept, because nothing
                       tells the commit of that program
    --print            print the rows and keep none

Exit 0 when each cell gave its values, 1 when a cell failed or was skipped, 2 on a usage error, 4 when the program does
not build, the host is not its own or the rows cannot be written, and 130 when a signal stopped the command.

`guard selftest tests.loop.test_beside` and `guard selftest tests.loop.test_beside_limits` do the tests of the module.
Complexity: one process for each cell and run.
"""

import argparse
import contextlib
import hashlib
import os
import signal
import sys
import threading
import time
from collections.abc import Mapping, Sequence
from concurrent import futures
from dataclasses import dataclass
from pathlib import Path

from assay.core import cells as cell_record
from assay.core import git, paths, pins, proc
from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.loop import bench, bench_rows, cells, database, heavy, machine
from assay.loop import history as loop_history

NAME = "beside"
TARGET = "bench_alloc_memory"
SUITE = cell_record.Suite(NAME, Path("bench") / TARGET, "", "", ("memory", "frames"), ())
# The pins of the allocators of the program.  The C library is the one of the host.
REFERENCES = ("jemalloc", "mimalloc", "snmalloc")
ALLOCATORS = frozenset({"ours-helper", "ours", "mimalloc", "jemalloc", "jemalloc-bg", "snmalloc", "glibc"})
RUNS = 5
CELLS_AT_ONE_TIME = 16
WAIT_S = 600.0
# The paths that decide the measured code: the code of the base, its flags and the references (the commit).
CODE_PATHS = ("include", "src", "cmake", "CMakeLists.txt", "CMakePresets.json", pins.PINS_PATH)
# The file with the flags and the targets of the benches, which can have more lines than in the named commit.
BENCH_BUILD = "bench/CMakeLists.txt"
# The sources that decide the cells and how the program calls each allocator.
PROGRAM_SOURCES = (
    "bench/bench_alloc_memory.cpp",
    "bench/bench_alloc_cells_process.h",
    "bench/bench_alloc_cells_table.h",
    "bench/bench_alloc_scaling_rows.h",
)
DIGEST_LETTERS = 16
PERCENT = 100.0
BUILD_JOBS = 64


class BesideError(Exception):
    """The command cannot build, measure or keep.  The text tells what to do."""


@dataclass(frozen=True, slots=True)
class Request:
    """The command line of a measurement (the options)."""

    tree: Path
    commit: str
    runs: int
    jobs: int
    wait_s: float
    names: tuple[str, ...]
    should_build: bool
    should_keep: bool

    @property
    def can_keep(self) -> bool:
        """Tell if the options ask for a whole measurement, whose rows the command keeps (the options)."""
        return self.should_keep and self.should_build and not self.names and self.runs >= RUNS


# ── The program ────────────────────────────────────────────────────────────


def build_commands(tree: Path, has_host: bool) -> list[list[str]]:
    """Return the commands that configure and build the program.

    They take a lease of the slot pool with `loop heavy`.  In a step that holds the host, such a lease would wait for the
    lock of the step itself, so they run as they are.
    """
    configure = ["cmake", "--preset", bench.DEFAULT_PRESET]
    build = ["cmake", "--build", str(tree / bench.DEFAULT_BUILD), "--target", TARGET]
    if has_host:
        return [configure, [*build, "-j", str(BUILD_JOBS)]]
    leased = [sys.executable, str(tree / "utils" / "bin" / "loop"), "heavy", "-j", str(BUILD_JOBS), "--"]
    return [[*leased, *configure], [*leased, *build]]


def built_program(tree: Path, should_build: bool, has_host: bool) -> Path:
    """Configure and build the program in the build of the preset bench of a tree, and return its path.

    Raises:
        BesideError: If a step fails, or the program does not exist
        proc.ToolFailed: If a step cannot start
    """
    program = tree / bench.DEFAULT_BUILD / SUITE.program
    for words in build_commands(tree, has_host) if should_build else ():
        shown = " ".join(words[words.index("cmake") :])
        check_report.write_line(f"loop beside: {shown}")
        done = proc.run(
            proc.Command(
                words,
                cwd=tree,
                timeout_s=proc.BUILD_S,
                stdout=proc.Output.DISCARD,
                stderr=proc.Output.INHERIT,
            )
        )
        if done.exit != 0:
            raise BesideError(f"`{shown}` ends with {done.exit} in {tree}")
    if not os.access(program, os.X_OK):
        raise BesideError(f"the program {program} is not there.  Leave --no-build out")
    return program


def removed_lines(tree: Path, commit: str, path: str) -> int:
    """Return the count of the lines of a file of a commit that HEAD lacks.

    Raises:
        git.GitError: If git fails
    """
    numbers = git.run(tree, "diff", "--numstat", commit, "HEAD", "--", path).decode().split()
    return int(numbers[1]) if numbers and numbers[1].isdigit() else 0


def measured_commit(tree: Path, named: str) -> str:
    """Return the whole name of the commit that holds the measured code, or "" for a tree with a change (the commit).

    Raises:
        BesideError: If the named commit does not exist, or its code or its flags are not those of the tree
        git.GitError: If git fails
    """
    if not git.is_clean(tree):
        return ""
    if not named:
        return git.head(tree)
    commit = git.resolve(tree, named)
    if commit is None:
        raise BesideError(f"the tree {tree} knows no commit {named}")
    if not git.quiet_diff(tree, [commit, "HEAD", "--", *CODE_PATHS]):
        raise BesideError(
            f"one of {', '.join(CODE_PATHS)} of {named} differs from HEAD, so the program does not measure that commit"
        )
    if removed_lines(tree, commit, BENCH_BUILD):
        raise BesideError(
            f"{BENCH_BUILD} of HEAD lacks lines of {named}, so the program can have other flags.  It can only add lines"
        )
    return commit


def program_digest(tree: Path) -> str:
    """Return the digest of PROGRAM_SOURCES of a tree, which tells two versions of the program apart.

    Complexity: linear in the bytes of the sources.

    Raises:
        BesideError: If a source does not read
    """
    digest = hashlib.sha256()
    for name in PROGRAM_SOURCES:
        try:
            content = (tree / name).read_bytes()
        except OSError as problem:
            raise BesideError(f"the source {name} of the program does not read: {problem}") from None
        digest.update(f"{name} {len(content)}\n".encode())
        digest.update(content)
    return digest.hexdigest()[:DIGEST_LETTERS]


def reference_versions(tree: Path, libc: str) -> str:
    """Return the name and the version of each reference: the pins of the tree, and the C library of the host.

    Raises:
        BesideError: If the pins do not read, or one is absent
    """
    try:
        found = {pin.name: pin.version for pin in pins.load(tree / pins.PINS_PATH)}
        return ", ".join([*(f"{name} {found[name]}" for name in REFERENCES), libc])
    except (KeyError, OSError, ValueError) as problem:
        raise BesideError(f"the pins of {tree} do not give each of {', '.join(REFERENCES)}: {problem}") from None


# ── The runs ───────────────────────────────────────────────────────────────


def chosen_cells(listed: Sequence[cells.Cell], names: Sequence[str]) -> list[cells.Cell]:
    """Return the named cells of a list, or all of them with no name.

    Raises:
        BesideError: If the list lacks a name or an allocator
    """
    lacking = ALLOCATORS - {cell.name.rpartition("/")[2] for cell in listed}
    if lacking:
        raise BesideError(
            f"the program has no cell of {', '.join(sorted(lacking))}.  Install its source with "
            f"`python3 utils/bin/setup install {' '.join(REFERENCES)}`, and build the program again"
        )
    unknown = sorted(set(names) - {cell.name for cell in listed})
    if unknown:
        raise BesideError(f"the program has no cell {unknown[0]}")
    return [cell for cell in listed if not names or cell.name in names]


def run_cells(
    program: Path, chosen: Sequence[cells.Cell], runs: int, jobs: int, stop: threading.Event
) -> list[cells.Outcome]:
    """Run each cell `runs` times, `jobs` cells at one time, one round of all cells after the other (the host).

    The cells of one moment take at most the share cells.MEMORY_SHARE of the free memory.  A round of all cells comes
    before the next one, so a slow change of the host is in the range of each cell.

    When the event `stop` is set, and when an interrupt comes, each running cell ends and no other one starts.
    """
    available = heavy.available_gb()
    share = (cells.UNKNOWN_GB if available is None else available) * cells.MEMORY_SHARE
    room = cells.Room(int(share * heavy.BYTES_PER_GB))

    def job(cell: cells.Cell) -> cells.Outcome:
        """Run one cell when the room has its memory, unless the command stops."""
        with room.held(cell.size):
            if stop.is_set():
                return cells.Outcome(cell.name, failure=cells.STOPPED)
            return cells.run_cell(program, cell, SUITE, stop)

    with futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        try:
            return list(pool.map(job, [cell for _ in range(runs) for cell in chosen]))
        except BaseException:
            # The end of the pool waits for each job, so the jobs must end now.
            stop.set()
            pool.shutdown(wait=False, cancel_futures=True)
            raise


def has_whole_host(tree: Path) -> bool:
    """Tell if the command runs in a step that holds the whole host already, such as a step of `loop nightly` (the host).

    Raises:
        BesideError: If the command runs in a different heavy step, whose lease shares the host
    """
    if heavy.is_host_step(tree):
        return True
    if os.environ.get(heavy.STEP_VARIABLE):
        raise BesideError(
            "the command runs inside of a heavy step, whose lease shares the host, so the host is not quiet.  Run "
            "`loop beside` with no `loop heavy` around it"
        )
    return False


# ── The rows ───────────────────────────────────────────────────────────────


def kinds_of(values: Mapping[str, float]) -> dict[str, tuple[str, float]]:
    """Return the unit and the value of each kind of one run (the rows).

    Raises:
        BesideError: If a value of each cell is absent or zero
    """
    try:
        live, full, peak = values["memory.live"], values["memory.full"], values["memory.peak"]
        kinds = {
            "live": ("bytes", live),
            "full": ("bytes", full),
            "peak": ("bytes", peak),
            "extra": ("percent", (peak - live) * PERCENT / live),
            "full-huge": ("percent", values["memory.full-huge"] * PERCENT / full),
            "full-offered": ("percent", values["memory.full-offered"] * PERCENT / full),
        }
        fresh = {"fresh-huge": ("percent", values["frames.huge"] * PERCENT / values["frames.asked"])}
    except (KeyError, ZeroDivisionError) as problem:
        raise BesideError(f"a run of the program gives no usable value: {problem!r}") from None
    after = {
        kind.removeprefix("memory."): ("bytes", value)
        for kind, value in values.items()
        if kind.startswith(("memory.held-", "memory.offered-"))
    }
    return kinds | after | fresh


def rows_of(outcomes: Sequence[cells.Outcome]) -> list[database.BenchRow]:
    """Return the rows of the runs that gave values, in the order of the runs and of the kinds (the rows).

    Complexity: linear in the values.

    Raises:
        BesideError: As kinds_of()
    """
    values: dict[tuple[str, str, str], list[float]] = {}
    for outcome in outcomes:
        if outcome.values:
            for kind, (unit, value) in kinds_of(outcome.values).items():
                values.setdefault((outcome.cell, kind, unit), []).append(value)
    return [bench_rows.summed(*key, found) for key, found in values.items()]


def lines_of(rows: Sequence[database.BenchRow]) -> list[str]:
    """Return a table for each work and range of sizes, with a line for each allocator and a column for each kind.

    Complexity: linear in the rows.
    """
    families: dict[str, dict[str, dict[str, database.BenchRow]]] = {}
    for row in rows:
        family, _, allocator = row.name.rpartition("/")
        families.setdefault(family, {}).setdefault(allocator, {})[row.kind] = row
    lines: list[str] = []
    for family, allocators in families.items():
        kinds = list(next(iter(allocators.values())).values())
        cells_of = [[name, *(bench_rows.numbers(row) for row in held.values())] for name, held in allocators.items()]
        table = [[family, *(f"{row.kind} {bench_rows.shown_unit(row)}" for row in kinds)], *cells_of]
        widths = [max(map(len, column)) for column in zip(*table, strict=True)]
        for head, *cells_ in table:
            numbers = (text.rjust(width) for text, width in zip(cells_, widths[1:], strict=True))
            lines.append("  ".join((head.ljust(widths[0]), *numbers)))
        lines.append("")
    return lines


# ── The command ────────────────────────────────────────────────────────────


def measured_cells(
    request: Request, program: Path, chosen: Sequence[cells.Cell], digest: str, has_host: bool
) -> tuple[str, list[cells.Outcome]]:
    """Run the cells while the host is quiet, and return the start and the outcomes (the host).

    Raises:
        BesideError: If a landing started, or the program changed before its last run
        heavy.WindowRefused: If the host gives no quiet window
    """
    stop = threading.Event()
    bounds = heavy.WindowBounds(request.wait_s, heavy.WINDOW_DRAIN_S)
    window = contextlib.nullcontext() if has_host else heavy.quiet_window(request.tree, bounds)
    with window, heavy.gate_watch(request.tree, stop) as has_gate:
        moment, started = loop_history.iso_now(), time.monotonic()
        minutes = sum(cell.seconds for cell in chosen) * request.runs / request.jobs / 60
        check_report.write_line(
            f"loop beside: {len(chosen)} cells, {request.runs} runs of each, about {minutes:.0f} minutes"
        )
        outcomes = run_cells(program, chosen, request.runs, request.jobs, stop)
    check_report.write_line(f"loop beside: the runs took {time.monotonic() - started:.0f} s")
    if has_gate.is_set():
        raise BesideError(
            "a landing started, and it goes first.  The cells ended, and no row is kept.  Run the command again after it"
        )
    if cell_record.digest_of(program) != digest:
        raise BesideError(f"{program} changed while its cells ran, so no row is kept.  Run the command again")
    return moment, outcomes


def measure(request: Request, work: Path | None = None) -> int:
    """Build, run and keep one measurement (the docstring of the module).

    `work` is the work directory of the gate, or None for the one of this host.

    Raises:
        BesideError: If a step cannot go on
        cell_record.CellError: If the program gives no list
        database.DatabaseError: If the rows cannot be written
        git.GitError: If git fails
        heavy.WindowRefused: If the host gives no quiet window
        KeyboardInterrupt: If a signal came.  The cells ended first
        OSError: If the program does not read
        proc.ToolFailed: If the program cannot start
    """
    has_host = has_whole_host(request.tree)
    commit = measured_commit(request.tree, request.commit)
    sources = program_digest(request.tree)
    program = built_program(request.tree, request.should_build, has_host)
    digest = cell_record.digest_of(program)
    if measured_commit(request.tree, request.commit) != commit or program_digest(request.tree) != sources:
        raise BesideError(f"the tree {request.tree} changed during the build.  Run the command again")
    chosen = chosen_cells(cells.read_list(program), request.names)
    facts = machine.read_machine()
    versions = reference_versions(request.tree, facts.libc)
    moment, outcomes = measured_cells(request, program, chosen, digest, has_host)
    rows = rows_of(outcomes)
    check_report.write_line("\n".join(lines_of(rows)))
    lost = list(dict.fromkeys(f"{item.cell}: {item.failure or item.skip}" for item in outcomes if not item.values))
    if lost:
        text = "\n".join(lost)
        check_report.write_line(f"loop beside: these runs gave no value, so no row is kept\n{text}", is_error=True)
        return ExitCode.FINDINGS
    if not request.can_keep:
        check_report.write_line("loop beside: no row is kept, because the options ask for a part or for a print alone")
        return ExitCode.OK
    if not commit:
        check_report.write_line(
            "loop beside: the tree has a changed file, so no commit holds the measured code and no row is kept",
            is_error=True,
        )
        return ExitCode.OK
    condition = f"quiet host, {request.jobs} cells of 8 threads at one time, each on one node"
    bench_rows.keep(NAME, commit, moment, condition, rows, versions, work, facts, sources)
    check_report.write_line(f"loop beside: {len(rows)} rows of the commit {commit} are kept")
    return ExitCode.OK


def main(argv: list[str]) -> int:
    """Measure the memory of each allocator (the docstring of the module gives the options and the exit codes)."""
    parser = argparse.ArgumentParser(
        prog="loop beside", description="measure the memory of a program with our allocator beside four others"
    )
    parser.add_argument("--tree", type=Path, default=paths.REPO_ROOT, metavar="TREE", help="the tree to measure")
    parser.add_argument("--commit", default="", metavar="REVISION", help="the commit that the rows name; preset HEAD")
    parser.add_argument("--runs", type=int, default=RUNS, metavar="N", help=f"the runs of each cell; preset {RUNS}")
    parser.add_argument(
        "-j",
        "--jobs",
        type=int,
        default=CELLS_AT_ONE_TIME,
        metavar="N",
        help=f"the cells at one time; preset {CELLS_AT_ONE_TIME}",
    )
    parser.add_argument(
        "--wait", type=float, default=WAIT_S, metavar="SECONDS", help=f"the wait for a quiet host; preset {WAIT_S:g}"
    )
    parser.add_argument("--cell", dest="names", action="append", default=[], metavar="NAME", help="only this cell")
    parser.add_argument("--no-build", dest="should_build", action="store_false", help="take the program of the build")
    parser.add_argument("--print", dest="should_keep", action="store_false", help="print the rows and keep none")
    options = parser.parse_args(argv)
    if options.runs < 1 or options.jobs < 1 or options.wait <= 0:
        parser.error("give --runs, -j and --wait a number above 0")
    request = Request(
        options.tree.resolve(),
        options.commit,
        options.runs,
        options.jobs,
        options.wait,
        tuple(options.names),
        options.should_build,
        options.should_keep,
    )
    try:
        with heavy.stop_signals_handled(signal.default_int_handler):
            return measure(request)
    except KeyboardInterrupt:
        check_report.write_line("loop beside: a signal stopped the command.  Its cells ended first", is_error=True)
        return heavy.SIGNAL_EXIT_BASE + signal.SIGINT
    except (
        BesideError,
        cell_record.CellError,
        database.DatabaseError,
        git.GitError,
        heavy.WindowRefused,
        proc.ToolFailed,
        OSError,
    ) as problem:
        check_report.write_line(f"loop beside: {problem}", is_error=True)
        return ExitCode.TOOL_FAILED
