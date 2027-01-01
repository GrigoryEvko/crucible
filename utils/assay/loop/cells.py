"""loop cells — measure each cell of a program of cells in a build, and write the record of the build.

Usage
    loop cells BUILD_DIR [--suite NAME] [-j N] [--runs N] [--program PATH] [--cell NAME]... [--fresh]

    The command runs the program of a suite in the build with
    `--cell NAME --counts`, some times for each cell.  It writes the values
    into the record of the suite in the build (assay.core.cells, the suites).
    With no --suite, the suite is alloc, the cells of the allocator.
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
    in the ledger of the tree needs no more.  Each other cell gets as
    many runs with no compaction as the command has runs for each cell.  A run
    beside a compaction goes again after all the others, in at most
    SETTLE_PASSES passes.  Each pass first waits for the end of the compaction,
    for at most CALM_LIMIT_S.  So a change that keeps the page faults never
    waits, and a compaction costs time only for a cell that differs.

    The record holds the values of each run.  A run that skips in such a pass
    changes nothing, because the cell has its values.  A cell whose count does
    not stand after the last pass gets a line with its counts, and the last
    line of the command gives the number of these cells.

The narrow losses
    A cell whose instructions pass the limit of a row by no more than the
    noise runs NARROW_LOSS_RUNS times more after all the others (the narrow
    losses of assay.core.cells).  A larger loss needs no more runs.

The kept record
    The gate keeps the record of each green round in the cache of its suite
    (keep_record()), so no request writes one.  The key is the digest of the
    parts of the program that the kernel loads (loaded_digest()), and the facts
    of the host and of the tool that can change a value (host_facts()).  A
    changed comment gives the same key.  A moved line can give another one,
    because a contract holds its line in the code.

    The key does not hold the count of the CPUs or the CPUs of each last cache.
    A parallel loop reads the two for its count of shards
    (fixy/concurrent/ParallelismRule.h).  So each cell of the suite door fixes
    its count of shards itself, and its value depends on neither fact.

    A cell whose page faults do not stand is not in the kept record, and a cell
    with no value in any run is not there either.  The line of keep_record()
    names each such cell, or the reason to keep nothing.

    A program with a kept record needs no run of the cells that it holds, and
    the rules judge that record against the rows of the tree.  Else each cell
    runs one time first.  A cell that agrees with the last kept record of the
    host, and that is no loss against the rows of the tree, keeps the values of
    that record (agreeing_cells() of assay.core.cells).  Each other cell gets
    all its runs.
    No cell is left out, because only a run shows that a change does not reach
    it.  With --fresh, --program or --cell, with the caches off, or for a
    program with no loaded section, the command reads no kept record.

An exact loss
    When the build holds an earlier record of the same program, the new record
    keeps each larger value of an exact kind.  The gate runs a red test one
    more time alone, and a loss that shows only in some runs would then look
    like a flaky test.  The gate removes the record at the start of a round.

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
    The command removes the earlier record before the first run, so a record
    never holds the values of an earlier program.  The command writes the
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

import argparse
import contextlib
import hashlib
import json
import os
import signal
import threading
import time
from collections.abc import Callable, Iterator, Mapping, Sequence
from concurrent import futures
from dataclasses import dataclass, field, replace
from pathlib import Path

from assay.core import cache, cli, jobserver, paths, proc
from assay.core import cells as cell_record
from assay.core import ledger as rule_ledger
from assay.core import meter as cost_meter
from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.loop import heavy
from assay.readers import elf

# The start of each command: the program then gets the same addresses in each run (a run).
FIXED_ADDRESSES = ("setarch", "-R")
RUNS = 3
# The runs that a cell gets beside the others when its instructions pass the limit of a row by no more than the noise
# (the narrow losses of assay.core.cells).
NARROW_LOSS_RUNS = 9
# The most cells at one time (the room).  The count does not follow the slice of a build job (heavy.SLICE), so a change
# of that slice does not change the memory that the cells take side by side.
CELLS_AT_ONE_TIME = 32
# The counter of the pages that the kernel takes for a compaction, and the most passes that run the cells beside a
# compaction again.  Before each pass, the counter must stand still for CALM_S (the page faults).
VMSTAT = Path("/proc/vmstat")
COMPACTION_COUNTER = "compact_isolated"
SETTLE_PASSES = 4
CALM_S = 0.25
CALM_LIMIT_S = 15.0
# The files of the tool that measures (the kept record).
TOOL_FILES = ("utils/assay/loop/cells.py", "utils/assay/core/cells.py")
# The section of a program that holds the identity of its build, and the files of the kernel that tell the size of the
# last cache and the mode of the large pages (the kept record).
BUILD_ID_SECTION = ".note.gnu.build-id"
LAST_CACHE = Path("/sys/devices/system/cpu/cpu0/cache/index3/size")
LARGE_PAGES = Path("/sys/kernel/mm/transparent_hugepage/enabled")
# The exit code of the program for a cell that the host cannot run.
SKIPPED = 77
# The failure of a run that a stop of the command ended or kept from its start.
STOPPED = "the command stopped"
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


def rows_by_kind(ledger: rule_ledger.Ledger) -> dict[str, dict[str, float]]:
    """Return the value of each row of a ledger by its kind and its cell."""
    found: dict[str, dict[str, float]] = {}
    for key, entry in ledger.base.items():
        if not isinstance(entry.value, str):
            found.setdefault(key.kind, {})[key.entity] = float(entry.value)
    return found


def fault_rows(ledger: rule_ledger.Ledger) -> dict[str, float]:
    """Return the page faults of the row of each cell in a ledger that holds them (the page faults)."""
    return rows_by_kind(ledger).get(cell_record.FAULTS, {})


def read_rows(root: Path, suite: cell_record.Suite) -> dict[str, dict[str, float]]:
    """Return rows_by_kind() of the ledgers of a suite in a tree, with no row of a ledger that does not read.

    The rule itself refuses such a ledger.  With no row, each cell gets all its runs, with no compaction beside them.
    """
    found: dict[str, dict[str, float]] = {}
    for rule in suite.rules:
        try:
            found |= rows_by_kind(rule_ledger.read(rule_ledger.rule_of(rule), root))
        except ValueError, OSError:
            continue
    return found


def read_fault_rows(root: Path, suite: cell_record.Suite) -> dict[str, float]:
    """Return the page faults of the row of each cell of a suite in the ledgers of a tree (the page faults)."""
    return read_rows(root, suite).get(cell_record.FAULTS, {})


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


def run_until(command: proc.Command, stop: threading.Event) -> proc.Completed | None:
    """Run a command, and return its result, or stop its process group and return None when the event is set.

    Raises:
        proc.ToolFailed: If the command cannot start, or it runs past its limit
    """
    running = proc.start(command)
    while (done := running.poll(heavy.WAIT_S)) is None:
        if stop.is_set():
            running.stop()
            return None
    return done


def run_cell(program: Path, cell: Cell, suite: cell_record.Suite, stop: threading.Event | None = None) -> Outcome:
    """Run one cell of a suite one time, and give its state, with the pages of a compaction beside a measured run (a
    run).

    With an event, the run ends within heavy.WAIT_S of its set, and its outcome is a failure with STOPPED.

    Raises:
        OSError: If the counters of the kernel cannot be read
    """
    limit = max(LIMIT_FLOOR_S, LIMIT_FACTOR * cell.seconds)
    command = proc.Command([*FIXED_ADDRESSES, str(program), "--cell", cell.name, "--counts"], timeout_s=limit)
    before = compacted_pages()
    try:
        done = proc.run(command) if stop is None else run_until(command, stop)
    except proc.ToolFailed as problem:
        return Outcome(cell.name, failure=str(problem))
    if done is None:
        return Outcome(cell.name, failure=STOPPED)
    pages, lines = compacted_pages() - before, error_lines(done)
    if done.exit == SKIPPED:
        return Outcome(cell.name, skip=lines[-1] if lines else "the program gives no reason")
    if done.exit != 0:
        return Outcome(cell.name, failure=f"the program ends with {done.exit}: {' / '.join(lines) or 'no reason'}")
    try:
        values = cell_record.parse_line(done.out, cell.name, suite)
    except cell_record.CellError as problem:
        return Outcome(cell.name, failure=str(problem))
    if not values and not lines:
        return Outcome(cell.name, failure="the program gives no value and no reason")
    return Outcome(cell.name, {**values, cell_record.COMPACTED: pages}, tuple(lines))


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


def loaded_digest(program: Path) -> str:
    """Return the digest of the parts of a program that the kernel loads: the ELF header, the program headers, the code
    and the data (the kept record).

    The debug information and the identity of the build are not in it.  The place and the count of the section headers
    are not in it either, because the debug information changes them.  A program with no loaded section gives no text,
    because its digest would be the same for each such program.  A file that is no ELF file gives the digest of all its
    bytes.

    Raises:
        OSError: If the file cannot be read
        elf.ElfError: If the ELF file is damaged
    """
    if not elf.is_elf(program):
        return cell_record.digest_of(program)
    with elf.mapped(program) as member:
        loaded = [
            section
            for section in member.sections()
            if section.flags & elf.SHF_ALLOC and section.name != BUILD_ID_SECTION
        ]
        if not loaded:
            return ""
        # The header holds e_shoff after e_phoff, and the fields of the section headers after e_phentsize and e_phnum.
        header = bytes(member.buffer[: elf.HEADER_SIZE])
        table = int.from_bytes(header[elf.PROGRAM_TABLE_AT : elf.SECTION_TABLE_AT], "little")
        count = int.from_bytes(header[elf.TABLE_SIZES_AT + 2 : elf.TABLE_SIZES_AT + 4], "little")
        digest = hashlib.sha256(header[: elf.SECTION_TABLE_AT])
        digest.update(header[elf.SECTION_TABLE_AT + 8 : elf.TABLE_SIZES_AT + 4])
        digest.update(member.buffer[table : table + count * elf.PROGRAM_HEADER_SIZE])
        for section in loaded:
            digest.update(f"{section.name} {section.address} {section.size}\n".encode())
            if section.kind != elf.SHT_NOBITS:
                digest.update(member.data(section))
    return digest.hexdigest()


def host_facts(root: Path) -> list[str]:
    """Return what can change a value with no change of the program (the kept record): the tool of a tree, the kernel,
    the processor and its last cache, the mode of the large pages, and the C library.

    Raises:
        OSError: If a file of the tool or the C library cannot be read
    """
    tool = [cell_record.digest_of(root / name) for name in TOOL_FILES]
    model = {line for line in read_fact(Path("/proc/cpuinfo")).splitlines() if line.startswith("model name")}
    maps = read_fact(Path("/proc/self/maps")).splitlines()
    libraries = sorted({line.split()[-1] for line in maps if "/libc.so" in line})
    return [
        str(cell_record.FORMAT),
        *tool,
        os.uname().release,
        *sorted(model),
        *(read_fact(path) for path in (LAST_CACHE, LARGE_PAGES)),
        *(cell_record.digest_of(Path(name)) for name in libraries),
    ]


def read_fact(path: Path) -> str:
    """Return the text of a file of the kernel, or no text for a host that has no such file."""
    try:
        return path.read_text(encoding="utf-8", errors="replace").strip()
    except OSError:
        return ""


def kept_builds(program: Path, root: Path, suite: cell_record.Suite) -> tuple[Path, Path] | None:
    """Return the directory of the kept record of a program of a suite, and the one of the last kept record, for the
    same host and the tool of a tree.

    The result is None when the caches are off, and for a program with no loaded section (the kept record).

    Raises:
        OSError: If the program cannot be read
        elf.ElfError: If the program is damaged
    """
    store, digest = cache.cache_root(suite.store), loaded_digest(program)
    if store is None or not digest:
        return None
    facts = host_facts(root)
    exact, last = (store / hashlib.sha256(json.dumps(key).encode()).hexdigest() for key in ([*facts, digest], facts))
    return exact, last


def read_kept(directory: Path, runs: int, suite: cell_record.Suite) -> cell_record.Cells | None:
    """Return a kept record of a suite with at least `runs` runs of each cell, or None (the kept record).

    The read gives the record the time of its last use, which the limits of the cache read.
    """
    try:
        kept = cell_record.read_record(directory, suite)
        if kept is None or kept.runs < runs:
            return None
        os.utime(cell_record.record_path(directory, suite))
    except cell_record.CellError, OSError:
        return None
    return kept


def keep_record(build: Path, root: Path, suite: cell_record.Suite) -> str:
    """Keep the record of a suite in a build of a tree for later programs, and tell what it does not keep (the kept
    record).

    Only the gate calls this function, after a green round.  The kept record leaves out each cell whose page faults do
    not stand, and each cell with no value in any run, so a later program gives that cell all its runs.  A record with a
    failed cell or a skipped cell is not kept.

    Returns:
        "" when the kept record holds each cell, else a line with the reason

    Raises:
        OSError: If the store cannot be written
        cell_record.CellError: If the record does not read
        elf.ElfError: If the program is damaged
    """
    record = cell_record.read_record(build, suite)
    if record is None:
        return "no record of the cells is kept, because the build has none"
    builds = kept_builds(build / suite.program, root, suite)
    if builds is None:
        return "no record of the cells is kept, because the caches are off or the program has no loaded section"
    if record.failed or record.skipped:
        states = f"{len(record.failed)} cells failed and {len(record.skipped)} cells skipped"
        return f"no record of the cells is kept, because {states}"
    left_out = {
        "their page faults do not stand": list(cell_record.unsettled(record, read_fault_rows(root, suite))),
        "no run gives a value": [name for name in sorted(record.values) if cell_record.is_empty(record.values[name])],
    }
    names = {name for held in left_out.values() for name in held}
    if names == record.values.keys():
        return "no record of the cells is kept, because no cell has values that stand"
    for directory in builds:
        directory.mkdir(parents=True, exist_ok=True)
        cell_record.write_record(directory, cell_record.without(record, names), suite)
    cache.hold_bound(builds[0].parent, cache.LIMITS[suite.store])
    return ".  ".join(
        f"the kept record leaves out {len(held)} of {len(record.values)} cells, because {reason}: {' '.join(held)}"
        for reason, held in left_out.items()
        if held
    )


def run_each(pool: futures.Executor, job: Callable[[Cell], Outcome], each_run: Sequence[Cell]) -> list[Outcome]:
    """Run each cell of a list in a pool, and each skipped run one more time (a run).

    Args:
        pool: The threads of the runs
        job: The run of one cell
        each_run: The cell of each run
    """
    outcomes = list(pool.map(job, each_run))
    skips = [index for index, outcome in enumerate(outcomes) if outcome.skip]
    for index, outcome in zip(skips, pool.map(job, [each_run[index] for index in skips]), strict=True):
        if outcome.values:
            line = f"{outcome.cell} skipped one run, and a second run gave its values: {outcomes[index].skip}"
            check_report.write_line(f"loop cells: {line}", is_error=True)
        outcomes[index] = outcome
    return outcomes


def measure(
    program: Path,
    digest: str,
    cells: Sequence[Cell],
    runs: int,
    jobs: int,
    rows: Mapping[str, Mapping[str, float]],
    suite: cell_record.Suite,
    kept: cell_record.Cells | None = None,
) -> cell_record.Cells:
    """Run each cell `runs` times in the room, the longest first, and join the runs (the room).

    With a kept record, each of its cells runs one time first.  A cell that agrees with it and with the rows keeps its
    values, and each other cell gets its other runs (the kept record).

    Complexity: one process for each cell and run, one more for each skipped run, at most SETTLE_PASSES more for each
    run beside a compaction, and NARROW_LOSS_RUNS more for each narrow loss.

    Args:
        program: The program
        digest: The digest of the program before it gave its list
        cells: The cells to run
        runs: The count of the runs of each cell
        jobs: The most cells at one time
        rows: The value of each row of the tree by its kind and its cell
        suite: The suite of the program
        kept: The last kept record of this host, or None to give each cell all its runs

    Raises:
        cell_record.CellError: If the program is a different file after the last run (the record)
        jobserver.JobserverError: If the jobserver of the slots cannot be used
        OSError: If the program or the pool cannot be read
    """
    ordered = sorted(cells, key=lambda cell: (-cell.seconds, -cell.size, cell.name))
    known = frozenset(kept.values) if kept is not None else frozenset()
    agreed: frozenset[str] = frozenset()
    each_run = [cell for cell in ordered for _ in range(1 if cell.name in known else runs)]
    available = heavy.available_gb()
    room = Room(int((UNKNOWN_GB if available is None else available) * MEMORY_SHARE * heavy.BYTES_PER_GB))
    stop = threading.Event()
    with slots_of_host(jobs) as client, futures.ThreadPoolExecutor(max_workers=jobs) as pool:

        def job(cell: Cell) -> Outcome:
            """Run one cell when the room has its memory and a slot, unless the command stops."""
            with room.held(cell.size), held_slots(client, cell.threads):
                if stop.is_set():
                    return Outcome(cell.name, failure=STOPPED)
                return run_cell(program, cell, suite)

        try:
            outcomes = run_each(pool, job, each_run)
            if kept is not None:
                record = merged(digest, runs, outcomes)
                agreed = cell_record.agreeing_cells(record, kept, rows)
                other = [cell for cell in ordered if cell.name in known & record.values.keys() - agreed]
                line = f"{len(agreed)} cells agree with the kept record in one run, and {len(other)} cells do not"
                check_report.write_line(f"loop cells: {line}", is_error=True)
                # Each outcome counts, also a skip: a cell with fewer runs than the record states is a skipped cell.
                outcomes += run_each(pool, job, [cell for cell in other for _ in range(runs - 1)])
            for _ in range(SETTLE_PASSES):
                record = merged(digest, runs, outcomes)
                calm = {
                    name: record.values[name].get(cell_record.COMPACTED, ()).count(0)
                    for name in cell_record.unsettled(record, rows.get(cell_record.FAULTS, {}))
                    if name not in agreed
                }
                again = [cell for cell in ordered for _ in range(runs - calm.get(cell.name, runs))]
                if not again:
                    break
                line = f"{len(again)} runs go again, because the host compacted its memory beside them"
                check_report.write_line(f"loop cells: {line}", is_error=True)
                wait_for_calm()
                outcomes += [outcome for outcome in pool.map(job, again) if not outcome.skip]
            narrow = cell_record.narrow_losses(merged(digest, runs, outcomes), rows) - agreed
            if narrow:
                line = f"{len(narrow)} cells pass a row by no more than the noise, so each runs {NARROW_LOSS_RUNS} times more"
                check_report.write_line(f"loop cells: {line}", is_error=True)
                more = [cell for cell in ordered if cell.name in narrow for _ in range(NARROW_LOSS_RUNS)]
                outcomes += [outcome for outcome in pool.map(job, more) if not outcome.skip]
        except BaseException:
            # The end of the pool waits for each job, so a job that waits for the room or a slot must start no program.
            stop.set()
            pool.shutdown(wait=False, cancel_futures=True)
            raise
    if cell_record.digest_of(program) != digest:
        raise cell_record.CellError(f"{program} changed while its cells ran.  Measure the cells again")
    found = merged(digest, runs, outcomes)
    return found if kept is None else cell_record.with_kept(found, kept, agreed)


def read_earlier(build: Path, digest: str, suite: cell_record.Suite) -> cell_record.Cells | None:
    """Return the record of a suite that a build holds when it measures the present program, and else None (an exact
    loss)."""
    try:
        earlier = cell_record.read_record(build, suite)
    except cell_record.CellError:
        return None
    return earlier if earlier is not None and earlier.program == digest else None


def measure_build(
    build: Path, digest: str, cells: Sequence[Cell], options: argparse.Namespace, suite: cell_record.Suite
) -> cell_record.Cells:
    """Return the record of each cell of the program of a suite in a build, from the kept record when it is there.

    The record also holds each exact loss of an earlier record of the same program in the build.  So only a new round of
    the gate, which removes the record, starts with none.

    Raises:
        cell_record.CellError: If the program is a different file after the last run (the record)
        jobserver.JobserverError: If the jobserver of the slots cannot be used
        OSError: If the program, the pool or the store cannot be read
    """
    program, rows = options.program or build / suite.program, read_rows(paths.REPO_ROOT, suite)
    earlier = read_earlier(build, digest, suite)
    cell_record.record_path(build, suite).unlink(missing_ok=True)
    builds = None if options.is_fresh or options.program else kept_builds(program, paths.REPO_ROOT, suite)
    kept = read_kept(builds[0], options.runs, suite) if builds is not None else None
    if kept is not None:
        check_report.write_line("loop cells: the program is known, so its kept record stands with no run")
        found = replace(kept, program=digest)
        absent = [cell for cell in cells if cell.name not in kept.values]
        if absent:
            check_report.write_line(f"loop cells: {len(absent)} cells are not in the kept record, and they run")
            measured = measure(program, digest, absent, kept.runs, options.jobs, rows, suite)
            found = replace(measured, values={**kept.values, **measured.values}, notes={**kept.notes, **measured.notes})
    else:
        last = read_kept(builds[1], options.runs, suite) if builds is not None else None
        found = measure(program, digest, cells, options.runs, options.jobs, rows, suite, last)
    return found if earlier is None else cell_record.with_earlier_losses(found, earlier)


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
        "loop cells", "measure each cell of a program of cells in a build, and write the record of the build"
    )
    parser.add_argument("build_dir", metavar="BUILD_DIR", type=Path, help="the build that holds the program")
    parser.add_argument(
        "-j",
        "--jobs",
        type=int,
        default=CELLS_AT_ONE_TIME,
        metavar="N",
        help=f"the cells at one time; preset {CELLS_AT_ONE_TIME}",
    )
    parser.add_argument("--runs", type=int, default=RUNS, metavar="N", help=f"the runs of each cell; preset {RUNS}")
    suites = {suite.name: suite for suite in cell_record.SUITES}
    parser.add_argument(
        "--suite", choices=sorted(suites), default=cell_record.ALLOC.name, help="the program of cells; preset alloc"
    )
    parser.add_argument("--program", type=Path, metavar="PATH", help="the program; preset the one of the suite")
    parser.add_argument("--cell", dest="names", action="append", default=[], metavar="NAME", help="only this cell")
    parser.add_argument("--fresh", dest="is_fresh", action="store_true", help="read no kept record")
    options = parser.parse_args(argv)
    suite = suites[options.suite]
    build: Path = options.build_dir.resolve()
    program: Path = (options.program or build / suite.program).resolve()
    if options.jobs < 1 or options.runs < 1:
        parser.error("give -j and --runs a count of 1 or more")
    if not build.is_dir() or not program.is_file():
        parser.error(
            f"the build has no program {program}.  A build has it with the preset release-v3 or with CRUCIBLE_BENCH=ON"
        )
    started, rows = time.monotonic(), read_rows(paths.REPO_ROOT, suite)
    try:
        with heavy.stop_signals_handled(signal.default_int_handler):
            digest = cell_record.digest_of(program)
            if not options.names and read_earlier(build, digest, suite) is None:
                cell_record.record_path(build, suite).unlink(missing_ok=True)
            cells = read_list(program)
            unknown = sorted(set(options.names) - {cell.name for cell in cells})
            if unknown:
                parser.error(f"the program has no cell {unknown[0]}")
            if options.names:
                named = [cell for cell in cells if cell.name in options.names]
                found = measure(program, digest, named, options.runs, options.jobs, rows, suite)
                check_report.write_line("\n".join(value_lines(found)))
            else:
                found = measure_build(build, digest, cells, options, suite)
                cell_record.write_record(build, found, suite)
    except KeyboardInterrupt:
        check_report.write_line("loop cells: a signal stopped the command.  Its programs ended first", is_error=True)
        return heavy.SIGNAL_EXIT_BASE + signal.SIGINT
    except (cell_record.CellError, elf.ElfError, jobserver.JobserverError, proc.ToolFailed, OSError) as problem:
        check_report.write_line(f"loop cells: {problem}", is_error=True)
        return ExitCode.FINDINGS
    moved = cell_record.unsettled(found, rows.get(cell_record.FAULTS, {}))
    for line in state_lines(found, moved):
        check_report.write_line(line, is_error=True)
    check_report.write_line(
        f"loop cells: {len(found.values)} cells measured with {found.runs} runs each, {len(found.skipped)} skipped, "
        f"{len(found.failed)} failed, {len(moved)} with page faults that do not stand, in "
        f"{time.monotonic() - started:.0f} s"
    )
    return ExitCode.FINDINGS if found.failed else ExitCode.OK
