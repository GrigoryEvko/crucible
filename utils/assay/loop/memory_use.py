"""memory_use — the memory that a run of the gate really holds, beside the memory that the slot pool reserves for it.

Reason
    The memory budget of the slot pool (assay.loop.heavy, the budget) reserves
    the largest memory of one job for each slot.  The jobs seldom reach their
    peaks at the same time, so the budget can stop the pool while the host has
    free CPUs and free memory.  The record of each round holds the numbers for
    that question.

Samples
    A Sampler takes one sample each SAMPLE_S seconds while its block runs.
    It reads the control group with the smallest limit in the chain of this
    process (limited_group()), such as the slice of the user.  Each job of
    the host counts there, also a job of a different work tree.  A sample
    holds:
      * process_gb  the anonymous memory, the shared memory and the memory of
                    the kernel, less the slab that the kernel can take back.
                    The kernel cannot take the rest back without swap.
      * outside_gb  the anonymous memory of the processes that belong to no
                    lease (the memory outside the pool).
      * budget_gb   the memory of the group less its inactive page cache, as
                    available_gb() of assay.loop.heavy counts it.  It holds the
                    active page cache, which the kernel can also take back.
      * whole_gb    the whole memory of the group with its page cache, which
                    the kernel compares with the limit.
      * reserved_gb the sum of the reservations of the leases of the pool.
      * slots       the sum of their slots.
      * some_s and full_s  the seconds since the start in which some task, or
                    each task, of the group waited for memory (memory.pressure).
                    The page cache alone can bring the group to its limit, and
                    a task then waits while the kernel takes it back.  So a
                    stall alone does not tell that the processes need more.
      * high_events the count since the start of the times that the group was
                    above memory.high (memory.events).
    The block writes each sample to the table TABLE of the database of the
    gate (assay.loop.database) at once, so the samples of a run that a kill
    ended stay.  When the database gives an error, the block writes one line
    and keeps the later samples in memory only.

Memory outside the pool
    The group also holds the sessions of the user, their agents and the
    programs that a person starts by hand.  The pool cannot bound them.  The
    name of the marker of a lease gives the process that holds it.  Each
    descendant of such a process is a job of the pool, and each other process
    of the group is outside.  A forked child shares pages with its parent, and
    each of the two counts such a page.

Summary
    use() gives the MemoryUse of the samples: the sample with the most
    process_gb, the largest reservation, the means, the memory outside the pool
    at the start and at its maximum, and the stall time.  A host with no control
    group with a limit gives None and no sample.

Complexity: one read of seven small files, of the marker of each lease and of one file of each process of the group for
each sample.  On 2026-12-25, the read of 254 processes took 12 ms.

`guard selftest tests.loop.test_memory_use` does the test of the module.
"""

import re
import threading
import time
from collections.abc import Callable, Iterator
from dataclasses import astuple, dataclass, fields
from pathlib import Path
from types import TracebackType
from typing import Self

from assay.core import report as check_report
from assay.loop import database, heavy

# The seconds between two samples, and the table of the samples.
SAMPLE_S = 1.0
TABLE = "memory_samples"
STAT_FILE = "memory.stat"
PRESSURE_FILE = "memory.pressure"
EVENTS_FILE = "memory.events"
# The fields of memory.stat of the memory that the kernel cannot take back without swap, and the field that it can.
PROCESS_FIELDS = ("anon", "shmem", "kernel")
TAKEN_BACK_FIELD = "slab_reclaimable"
MICROSECONDS = 1e6
# The counter of memory.events of the times above memory.high.
HIGH_FIELD = "high"
# The directory of the processes, and the parent and the anonymous memory in kB of the file status of one (the memory
# outside the pool).  A kernel thread and an ended process have no such memory.
PROCESSES = Path("/proc")
PARENT_PATTERN = re.compile(rb"^PPid:\t(\d+)$", re.MULTILINE)
ANONYMOUS_PATTERN = re.compile(rb"^RssAnon:\s+(\d+) kB$", re.MULTILINE)


@dataclass(frozen=True, slots=True)
class Sample:
    """One sample of the memory of the control group and of the pool (the samples), at `second` after the start."""

    second: float
    process_gb: float
    outside_gb: float
    budget_gb: float
    whole_gb: float
    reserved_gb: float
    slots: int
    some_s: float
    full_s: float
    high_events: int


COLUMNS = tuple(field.name for field in fields(Sample))


@dataclass(frozen=True, slots=True)
class MemoryUse:
    """The summary of the samples of a run (the summary).

    `limit_gb` is the limit of the control group.  `peak` is the sample with the most process_gb.  Each field `most_`
    is the largest value of its column, `start_outside_gb` is the first value of outside_gb, and the means are over all
    samples.
    """

    limit_gb: float
    samples: int
    peak: Sample
    mean_process_gb: float
    mean_reserved_gb: float
    most_reserved_gb: float
    start_outside_gb: float
    most_outside_gb: float
    most_budget_gb: float
    most_whole_gb: float
    some_s: float
    full_s: float
    high_events: int


def limited_group(chain: list[Path]) -> Path | None:
    """Return the control group of a chain with the smallest limit (heavy.group_limit_bytes()), or None with no limit."""
    limits = [(limit, group) for group in chain if (limit := heavy.group_limit_bytes(group)) is not None]
    return min(limits)[1] if limits else None


def pressure_seconds(path: Path) -> tuple[float, float]:
    """Return the total seconds of the lines some and full of a file memory.pressure, or zeros when it does not read."""
    totals = {"some": 0.0, "full": 0.0}
    try:
        lines = path.read_text(encoding="ascii").splitlines()
    except OSError:
        return 0.0, 0.0
    for line in lines:
        name, *words = line.split()
        total = next((word.removeprefix("total=") for word in words if word.startswith("total=")), "")
        if name in totals and total.isdigit():
            totals[name] = int(total) / MICROSECONDS
    return totals["some"], totals["full"]


def memory_of(group: Path) -> tuple[float, float, float]:
    """Return process_gb, budget_gb and whole_gb of a control group (the samples)."""
    stat = group / STAT_FILE
    held = sum(heavy.counter_of(stat, name) for name in PROCESS_FIELDS) - heavy.counter_of(stat, TAKEN_BACK_FIELD)
    current = heavy.cgroup_bytes(group / "memory.current") or 0
    budget = current - heavy.reclaimable_bytes(group)
    return held / heavy.BYTES_PER_GB, budget / heavy.BYTES_PER_GB, current / heavy.BYTES_PER_GB


def lease_holders(pool: heavy.Pool) -> frozenset[int]:
    """Return the process that holds each lease of a pool, from the name of its marker (the memory outside the pool)."""
    markers = (pool.directory / heavy.LEASES_NAME).glob(f"*{heavy.MARKER_SUFFIX}")
    names = (path.name.partition("-")[0] for path in markers)
    return frozenset(int(name) for name in names if name.isdigit())


def outside_of(group: Path, holders: frozenset[int], processes: Path = PROCESSES) -> float:
    """Return outside_gb of a control group: the memory of each process with no lease holder above it.

    A process that ends during the read does not count.  Complexity: one read for each process of the group and of the
    groups below it.
    """
    memory: dict[int, int] = {}
    children: dict[int, list[int]] = {}
    for directory, _, _ in group.walk():
        try:
            numbers = (directory / "cgroup.procs").read_text(encoding="ascii").split()
        except OSError:
            continue
        for number in numbers:
            try:
                status = (processes / number / "status").read_bytes()
            except OSError:
                continue
            parent, anonymous = PARENT_PATTERN.search(status), ANONYMOUS_PATTERN.search(status)
            if parent is not None and anonymous is not None:
                memory[int(number)] = int(anonymous[1])
                children.setdefault(int(parent[1]), []).append(int(number))
    pending = list(holders)
    while pending:
        process = pending.pop()
        memory.pop(process, None)
        pending += children.pop(process, [])
    return sum(memory.values()) * 1024 / heavy.BYTES_PER_GB


class Sampler:
    """The thread that takes the samples of one run into the database, for the block of a with statement (the samples)."""

    __slots__ = ("_clock", "_group", "_logs", "_pool", "_samples", "_stop", "_thread")

    def __init__(
        self,
        logs: Path,
        group: Path | None = None,
        pool: heavy.Pool | None = None,
        clock: Callable[[], float] = time.monotonic,
    ) -> None:
        """Keep the folder of the logs of the run, the control group and the pool.  None gives those of this process."""
        self._logs = logs
        self._group = group if group is not None else limited_group(heavy.cgroup_chain())
        self._pool = pool if pool is not None else heavy.host_pool()
        self._clock = clock
        self._samples: list[Sample] = []
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, name="memory-use", daemon=True)

    def __enter__(self) -> Self:
        """Start the thread, when the process has a control group with a limit."""
        if self._group is not None:
            self._thread.start()
        return self

    def __exit__(
        self, kind: type[BaseException] | None, value: BaseException | None, trace: TracebackType | None
    ) -> None:
        """Stop the thread after its sample, and wait for it."""
        self._stop.set()
        if self._group is not None:
            self._thread.join()

    def _run(self) -> None:
        """Take samples until the stop, and write each one to the database at once."""
        work, run = database.place_of(self._logs)
        taken = self._taken()
        try:
            with database.opened(work, is_writer=True) as connection:
                for sample in taken:
                    database.insert(connection, TABLE, ("run", *COLUMNS), [(run, *astuple(sample))])
        except database.DatabaseError as problem:
            check_report.write_line(f"loop land: the later memory samples are not in the database: {problem}")
        for _ in taken:
            pass

    def _taken(self) -> Iterator[Sample]:
        """Take a sample each SAMPLE_S until the stop, keep each one, and give it."""
        assert self._group is not None
        started = self._clock()
        some_at_start, full_at_start = pressure_seconds(self._group / PRESSURE_FILE)
        high_at_start = heavy.counter_of(self._group / EVENTS_FILE, HIGH_FIELD)
        while True:
            process_gb, budget_gb, whole_gb = memory_of(self._group)
            outside_gb = outside_of(self._group, lease_holders(self._pool))
            markers = heavy.Lease(self._pool, 1, False).markers()
            some_s, full_s = pressure_seconds(self._group / PRESSURE_FILE)
            sample = Sample(
                round(self._clock() - started, 1),
                round(process_gb, 2),
                round(outside_gb, 2),
                round(budget_gb, 2),
                round(whole_gb, 2),
                round(sum(marker.reserved_gb for marker in markers), 2),
                sum(marker.used for marker in markers),
                round(some_s - some_at_start, 3),
                round(full_s - full_at_start, 3),
                heavy.counter_of(self._group / EVENTS_FILE, HIGH_FIELD) - high_at_start,
            )
            self._samples.append(sample)
            yield sample
            if self._stop.wait(SAMPLE_S):
                return

    def use(self) -> MemoryUse | None:
        """Return the summary of the samples after the block, or None with no sample (the summary)."""
        if self._group is None or not self._samples:
            return None
        samples = self._samples
        count = len(samples)
        return MemoryUse(
            round((heavy.group_limit_bytes(self._group) or 0) / heavy.BYTES_PER_GB, 1),
            count,
            max(samples, key=lambda sample: sample.process_gb),
            round(sum(sample.process_gb for sample in samples) / count, 1),
            round(sum(sample.reserved_gb for sample in samples) / count, 1),
            max(sample.reserved_gb for sample in samples),
            samples[0].outside_gb,
            max(sample.outside_gb for sample in samples),
            max(sample.budget_gb for sample in samples),
            max(sample.whole_gb for sample in samples),
            samples[-1].some_s,
            samples[-1].full_s,
            samples[-1].high_events,
        )
