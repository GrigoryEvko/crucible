"""loop cells — measure each cell of the allocator in a build, and write the record of the build.

Usage
    loop cells BUILD_DIR [-j N] [--runs N] [--program PATH] [--cell NAME]...

    The command runs the program bench_alloc_cells of the build with
    `--cell NAME --counts`, some times for each cell.  It writes the values
    into the record of the build (assay.core.cells).
    With --cell, the command measures only the named cells.  It prints their
    values, and it does not touch the record.

The list
    `PROGRAM --list` gives one line of JSON for each cell: its name, its
    expected seconds, the most memory that it takes and its threads.

A run
    setarch -R starts the program, so the kernel gives it the same addresses
    in each run.  Random addresses move the memory of a cell by one page.
    The end of a run gives one of three states (the states of
    assay.core.cells):
      exit 0    the output holds the values.  The lines of the standard error
                are the notes of the cell
      exit 77   the host cannot give the condition of the cell.  The last line
                of the standard error is the reason
      else      the run failed.  So did a run that passes its time limit, and
                a run whose output does not read
    A run that ends with 77 runs one time more after all the others, when
    their memory is free again.  One line tells when this second run gives the
    values.  Then one failed run makes a failed cell, and one skipped run a
    skipped cell.

The page faults
    A compaction of the memory of the host adds page faults to the runs beside
    it (the page faults of assay.core.cells).  The kernel counts the pages of
    each compaction in COMPACTION_COUNTER, and the command reads the counter
    before and after each run.  A cell whose smallest count is equal to its row
    in the ledger FAULT_RULE of the tree needs no more.  Each other cell gets as
    many runs with no compaction as the command has runs for each cell.  A run
    beside a compaction goes again after all the others, in at most
    SETTLE_PASSES passes.  Each pass first waits for the end of the compaction,
    for at most CALM_LIMIT_S.  So a change that keeps the page faults never
    waits, and a compaction costs time only for a cell that differs.

    The record holds the values of each run.  A run that skips in such a pass
    changes nothing, because the cell has its values.  A cell whose count does
    not stand after the last pass gets a line with its counts, and the last
    line of the command gives the number of these cells.

The room
    The values do not follow the load of the host, so cells run side by side.
      * The slots.  A cell takes one slot of a jobserver for each of its
        threads.  With a jobserver in MAKEFLAGS, or as a test of ctest, the
        command takes the slots of its caller.  With none, it takes
        a lease of the pool of the host (the pool of assay.loop.heavy).  A
        cell waits only for its first slot.  It takes each other slot that is
        free, so two large cells never wait for each other.
      * The memory.  The cells of one moment take at most MEMORY_SHARE of the
        available memory.  A cell that needs more than the whole room runs
        alone.
    The longest cells start first, so no long cell waits at the end for each
    short one.

The record
    The command removes the earlier record before the first run.  A record
    then never holds the values of an earlier program.  The command writes the
    record also when a cell failed, because a judge must see the failure.
    It takes the digest of the program before the list and again after the
    last run.  When the two differ, a build replaced the program in the middle,
    and the command writes no record.

A stop
    A signal of heavy.STOP_SIGNALS or a SIGINT stops the command.  No other
    cell starts, and the command waits for the end of the running ones.

Exit 0 when each cell is measured or skipped, 1 when a cell failed, the
program gives no list or the program changed, 2 on a usage error, and 130
when a signal stopped the command.

`guard selftest tests.loop.test_cells` does a test of the module.

Complexity: one process for each cell and run.
"""

import contextlib
import json
import os
import signal
import threading
import time
from collections.abc import Iterator, Mapping, Sequence
from concurrent import futures
from dataclasses import dataclass, field
from pathlib import Path

from assay.core import cells as cell_record
from assay.core import cli, jobserver, paths, proc
from assay.core import ledger as rule_ledger
from assay.core import meter as cost_meter
from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.loop import heavy

PROGRAM = Path("bench") / "bench_alloc_cells"
# The start of each command: the program then gets the same addresses in each run (a run).
FIXED_ADDRESSES = ("setarch", "-R")
RUNS = 3
# The counter of the pages that the kernel takes for a compaction, and the most passes that run the cells beside a
# compaction again.  Before each pass, the counter must stand still for CALM_S (the page faults).
VMSTAT = Path("/proc/vmstat")
COMPACTION_COUNTER = "compact_isolated"
SETTLE_PASSES = 4
CALM_S = 0.25
CALM_LIMIT_S = 15.0
# The rule whose ledger holds the row of the page faults of each cell.
FAULT_RULE = "alloc-work"
# The exit code of the program for a cell that the host cannot run.
SKIPPED = 77
# The part of the available memory that the cells of one moment can take, and the room of a host that gives no count.
MEMORY_SHARE = 0.5
UNKNOWN_GB = 1.0
LIST_S = 60.0
# The time limit of one run: this many times the expected seconds of the cell, and at least the floor.
LIMIT_FACTOR = 60.0
LIMIT_FLOOR_S = 120.0


@dataclass(frozen=True, slots=True)
class Cell:
    """One cell of the list of the program: its name, its expected seconds, its bytes and its threads."""

    name: str
    seconds: float
    size: int
    threads: int


@dataclass(frozen=True, slots=True)
class Outcome:
    """The end of one run (a run): the values and the notes, or the reason of a skip or of a failure."""

    cell: str
    values: dict[str, float] = field(default_factory=dict)
    notes: tuple[str, ...] = ()
    skip: str = ""
    failure: str = ""


class Room:
    """The bytes that the running cells share (the room)."""

    __slots__ = ("changed", "free", "running")

    def __init__(self, size: int) -> None:
        """Hold the bytes of the whole room."""
        self.free = size
        self.running = 0
        self.changed = threading.Condition()

    @contextlib.contextmanager
    def held(self, size: int) -> Iterator[None]:
        """Wait until some bytes fit, and hold them for the block.  Each size fits into an empty room."""
        with self.changed:
            self.changed.wait_for(lambda: self.running == 0 or size <= self.free)
            self.running += 1
            self.free -= size
        try:
            yield
        finally:
            with self.changed:
                self.running -= 1
                self.free += size
                self.changed.notify_all()


@contextlib.contextmanager
def held_slots(client: jobserver.Client, count: int) -> Iterator[None]:
    """Hold one slot of a jobserver for the block, and at most `count` slots when more are free (the room).

    Raises:
        jobserver.JobserverError: If the jobserver ended
    """
    slots = [client.take()]
    try:
        while len(slots) < count and (slot := client.try_take()) is not None:
            slots.append(slot)
        yield
    finally:
        for slot in slots:
            if slot is not None:
                client.give(slot)


@contextlib.contextmanager
def slots_of_host(jobs: int) -> Iterator[jobserver.Client]:
    """Give the jobserver of the caller, or of a new lease of the pool of the host with `jobs` slots (the room).

    The launcher of a test gives the jobserver of ctest in TEST_JOBSERVER_ENV and not in MAKEFLAGS.

    Raises:
        jobserver.JobserverError: If the jobserver cannot be used
        OSError: If the pool cannot be written
    """
    given = os.environ.get(jobserver.VARIABLE) or os.environ.get(cost_meter.TEST_JOBSERVER_ENV, "")
    with jobserver.client_of({jobserver.VARIABLE: given}) as client:
        if client is not None:
            yield client
            return
    with heavy.step_leased(paths.REPO_ROOT, jobs) as share:
        if share is None:
            raise jobserver.JobserverError("the pool of the host gives no lease")
        yield share.client


def parse_cell(line: str) -> Cell:
    """Read one line of the list of the program (the list).

    Raises:
        cell_record.CellError: If the line does not hold the name and the needs of a cell
    """
    where = f"the line {line!r} of the list"
    try:
        read = json.loads(line)
    except ValueError as problem:
        raise cell_record.CellError(f"{where} is no JSON ({problem})") from None
    held = cell_record.object_of(where, "line", read)
    name = held.get("cell")
    if not isinstance(name, str) or not cell_record.is_cell_name(name):
        raise cell_record.CellError(f"{where} holds no name of a cell")
    seconds, size, threads = (
        cell_record.number_of(where, kind, held.get(kind)) for kind in ("seconds", "bytes", "threads")
    )
    return Cell(name, seconds, int(size), max(1, int(threads)))


def error_lines(done: proc.Completed) -> list[str]:
    """Return the lines of the standard error of a command that are not blank."""
    return [line for line in proc.decoded(done.stderr).splitlines() if line.strip()]


def read_list(program: Path) -> list[Cell]:
    """Ask the program for its cells, and refuse a name that comes two times (the list).

    Raises:
        cell_record.CellError: If the program gives no list
        proc.ToolFailed: If the program cannot start or does not end
    """
    done = proc.run(proc.Command([str(program), "--list"], timeout_s=LIST_S))
    if done.exit != 0:
        reason = "\n".join(error_lines(done)) or "it gives no reason"
        raise cell_record.CellError(f"{program} --list ends with {done.exit}: {reason}")
    found = [parse_cell(line) for line in done.out.splitlines() if line.strip()]
    if not found:
        raise cell_record.CellError(f"{program} --list gives no cell")
    names: set[str] = set()
    for cell in found:
        if cell.name in names:
            raise cell_record.CellError(f"{program} --list gives the cell {cell.name} two times")
        names.add(cell.name)
    return found


def fault_rows(ledger: rule_ledger.Ledger) -> dict[str, float]:
    """Return the page faults of the row of each cell in the ledger of FAULT_RULE (the page faults)."""
    return {
        key.entity: float(entry.value)
        for key, entry in ledger.base.items()
        if key.kind == cell_record.FAULTS and not isinstance(entry.value, str)
    }


def read_fault_rows(root: Path) -> dict[str, float]:
    """Return fault_rows() of the ledger of a tree, or no row for a ledger that does not read.

    The rule itself refuses such a ledger.  With no row, each cell gets its runs with no compaction.
    """
    try:
        return fault_rows(rule_ledger.read(rule_ledger.rule_of(FAULT_RULE), root))
    except ValueError, OSError:
        return {}


def compacted_pages() -> int:
    """Return the pages that the kernel took for a compaction since its start (the page faults).

    A kernel with no such counter compacts nothing, so the count is 0.

    Raises:
        OSError: If the counters of the kernel cannot be read
    """
    for line in VMSTAT.read_text(encoding="ascii").splitlines():
        name, _, count = line.partition(" ")
        if name == COMPACTION_COUNTER:
            return int(count)
    return 0


def wait_for_calm() -> None:
    """Wait until the kernel takes no page for a compaction for CALM_S, and for at most CALM_LIMIT_S.

    Raises:
        OSError: If the counters of the kernel cannot be read
    """
    end, before = time.monotonic() + CALM_LIMIT_S, compacted_pages()
    while time.monotonic() < end:
        time.sleep(CALM_S)
        now = compacted_pages()
        if now == before:
            return
        before = now


def run_cell(program: Path, cell: Cell) -> Outcome:
    """Run one cell one time, and give its state, with the pages of a compaction beside a measured run (a run).

    Raises:
        OSError: If the counters of the kernel cannot be read
    """
    limit = max(LIMIT_FLOOR_S, LIMIT_FACTOR * cell.seconds)
    words = [*FIXED_ADDRESSES, str(program), "--cell", cell.name, "--counts"]
    before = compacted_pages()
    try:
        done = proc.run(proc.Command(words, timeout_s=limit))
    except proc.ToolFailed as problem:
        return Outcome(cell.name, failure=str(problem))
    pages, lines = compacted_pages() - before, error_lines(done)
    if done.exit == SKIPPED:
        return Outcome(cell.name, skip=lines[-1] if lines else "the program gives no reason")
    if done.exit != 0:
        return Outcome(cell.name, failure=f"the program ends with {done.exit}: {' / '.join(lines) or 'no reason'}")
    try:
        values = {**cell_record.parse_line(done.out, cell.name), cell_record.COMPACTED: pages}
        return Outcome(cell.name, values, tuple(lines))
    except cell_record.CellError as problem:
        return Outcome(cell.name, failure=str(problem))


def merged(program: str, runs: int, outcomes: Sequence[Outcome]) -> cell_record.Cells:
    """Join the runs of each cell into the record (a run).  Complexity: linear in the values.

    Args:
        program: The digest of the program
        runs: The count of the runs of each cell
        outcomes: The runs of all cells
    """
    failed: dict[str, str] = {}
    skipped: dict[str, str] = {}
    for item in outcomes:
        if item.failure:
            failed.setdefault(item.cell, item.failure)
        elif item.skip:
            skipped.setdefault(item.cell, item.skip)
    values: dict[str, dict[str, tuple[float, ...]]] = {}
    notes: dict[str, tuple[str, ...]] = {}
    for item in outcomes:
        if item.cell in failed or item.cell in skipped:
            continue
        kinds = values.setdefault(item.cell, {})
        for kind, value in item.values.items():
            kinds[kind] = (*kinds.get(kind, ()), value)
        if item.notes:
            notes[item.cell] = tuple(dict.fromkeys((*notes.get(item.cell, ()), *item.notes)))
    only_skipped = {name: reason for name, reason in skipped.items() if name not in failed}
    return cell_record.Cells(program, runs, values, notes, only_skipped, failed)


def measure(
    program: Path, digest: str, cells: Sequence[Cell], runs: int, jobs: int, rows: Mapping[str, float]
) -> cell_record.Cells:
    """Run each cell `runs` times in the room, the longest first, and join the runs (the room).

    Complexity: one process for each cell and run, one more for each skipped run, and at most SETTLE_PASSES more for
    each run beside a compaction.

    Args:
        program: The program
        digest: The digest of the program before it gave its list
        cells: The cells to run
        runs: The count of the runs of each cell
        jobs: The most cells at one time
        rows: The page faults of the row of each cell that has one

    Raises:
        cell_record.CellError: If the program is a different file after the last run (the record)
        jobserver.JobserverError: If the jobserver of the slots cannot be used
        OSError: If the program or the pool cannot be read
    """
    ordered = sorted(cells, key=lambda cell: (-cell.seconds, -cell.size, cell.name))
    each_run = [cell for cell in ordered for _ in range(runs)]
    available = heavy.available_gb()
    room = Room(int((UNKNOWN_GB if available is None else available) * MEMORY_SHARE * heavy.BYTES_PER_GB))
    stop = threading.Event()
    with slots_of_host(jobs) as client, futures.ThreadPoolExecutor(max_workers=jobs) as pool:

        def job(cell: Cell) -> Outcome:
            """Run one cell when the room has its memory and a slot, unless the command stops."""
            with room.held(cell.size), held_slots(client, cell.threads):
                return Outcome(cell.name, failure="the command stopped") if stop.is_set() else run_cell(program, cell)

        try:
            outcomes = list(pool.map(job, each_run))
            skips = [index for index, outcome in enumerate(outcomes) if outcome.skip]
            for index, outcome in zip(skips, pool.map(job, [each_run[index] for index in skips]), strict=True):
                if outcome.values:
                    line = f"{outcome.cell} skipped one run, and a second run gave its values: {outcomes[index].skip}"
                    check_report.write_line(f"loop cells: {line}", is_error=True)
                outcomes[index] = outcome
            for _ in range(SETTLE_PASSES):
                record = merged(digest, runs, outcomes)
                calm = {
                    name: record.values[name].get(cell_record.COMPACTED, ()).count(0)
                    for name in cell_record.unsettled(record, rows)
                }
                again = [cell for cell in ordered for _ in range(runs - calm.get(cell.name, runs))]
                if not again:
                    break
                line = f"{len(again)} runs go again, because the host compacted its memory beside them"
                check_report.write_line(f"loop cells: {line}", is_error=True)
                wait_for_calm()
                outcomes += [outcome for outcome in pool.map(job, again) if not outcome.skip]
        except BaseException:
            # The end of the pool waits for each job, so a job that waits for the room or a slot must start no program.
            stop.set()
            pool.shutdown(wait=False, cancel_futures=True)
            raise
    if cell_record.digest_of(program) != digest:
        raise cell_record.CellError(f"{program} changed while its cells ran.  Measure the cells again")
    return merged(digest, runs, outcomes)


def value_lines(cells: cell_record.Cells) -> list[str]:
    """Return one line for each kind of each cell, with the smallest and the largest value of its runs."""
    lines: list[str] = []
    for name, kinds in sorted(cells.values.items()):
        runs = max(cells.runs, *(len(values) for values in kinds.values()))
        for kind, values in sorted(kinds.items()):
            absent = f", absent in {runs - len(values)} of {runs} runs" if len(values) < runs else ""
            lines.append(f"{name}  {kind}  {min(values):,} to {max(values):,}{absent}")
        lines += [f"{name}  note: {note}" for note in cells.notes.get(name, ())]
    return lines


def state_lines(cells: cell_record.Cells, moved: Mapping[str, str]) -> list[str]:
    """Return one line for each skipped cell, each failed cell and each cell of `moved`, whose page faults do not stand."""
    lines = [f"loop cells: skipped {name}: {reason}" for name, reason in sorted(cells.skipped.items())]
    lines += [f"loop cells: failed {name}: {reason}" for name, reason in sorted(cells.failed.items())]
    return lines + [f"loop cells: the page faults of {name} do not stand: {text}" for name, text in moved.items()]


def main(argv: list[str]) -> int:
    """Measure the cells of a build (the docstring of the module gives the options and the exit codes)."""
    parser = cli.parser(
        "loop cells", "measure each cell of the allocator in a build, and write the record of the build"
    )
    parser.add_argument("build_dir", metavar="BUILD_DIR", type=Path, help="the build that holds the program")
    parser.add_argument(
        "-j", "--jobs", type=int, default=heavy.SLICE, metavar="N", help=f"the cells at one time; preset {heavy.SLICE}"
    )
    parser.add_argument("--runs", type=int, default=RUNS, metavar="N", help=f"the runs of each cell; preset {RUNS}")
    parser.add_argument("--program", type=Path, metavar="PATH", help=f"the program; preset BUILD_DIR/{PROGRAM}")
    parser.add_argument("--cell", dest="names", action="append", default=[], metavar="NAME", help="only this cell")
    options = parser.parse_args(argv)
    build: Path = options.build_dir.resolve()
    program: Path = (options.program or build / PROGRAM).resolve()
    if options.jobs < 1 or options.runs < 1:
        parser.error("give -j and --runs a count of 1 or more")
    if not build.is_dir() or not program.is_file():
        parser.error(
            f"the build has no program {program}.  A build has it with the preset release-v3 or with CRUCIBLE_BENCH=ON"
        )
    started, rows = time.monotonic(), read_fault_rows(paths.REPO_ROOT)
    try:
        with heavy.stop_signals_handled(signal.default_int_handler):
            if not options.names:
                cell_record.record_path(build).unlink(missing_ok=True)
            digest = cell_record.digest_of(program)
            cells = read_list(program)
            unknown = sorted(set(options.names) - {cell.name for cell in cells})
            if unknown:
                parser.error(f"the program has no cell {unknown[0]}")
            if options.names:
                named = [cell for cell in cells if cell.name in options.names]
                found = measure(program, digest, named, options.runs, options.jobs, rows)
                check_report.write_line("\n".join(value_lines(found)))
            else:
                found = measure(program, digest, cells, options.runs, options.jobs, rows)
                cell_record.write_record(build, found)
    except KeyboardInterrupt:
        check_report.write_line("loop cells: a signal stopped the command.  Its programs ended first", is_error=True)
        return heavy.SIGNAL_EXIT_BASE + signal.SIGINT
    except (cell_record.CellError, jobserver.JobserverError, proc.ToolFailed, OSError) as problem:
        check_report.write_line(f"loop cells: {problem}", is_error=True)
        return ExitCode.FINDINGS
    moved = cell_record.unsettled(found, rows)
    for line in state_lines(found, moved):
        check_report.write_line(line, is_error=True)
    check_report.write_line(
        f"loop cells: {len(found.values)} cells measured with {found.runs} runs each, {len(found.skipped)} skipped, "
        f"{len(found.failed)} failed, {len(moved)} with page faults that do not stand, in "
        f"{time.monotonic() - started:.0f} s"
    )
    return ExitCode.FINDINGS if found.failed else ExitCode.OK
