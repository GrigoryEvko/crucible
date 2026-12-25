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
      * budget_gb   the memory of the group less its inactive page cache, as
                    available_gb() of assay.loop.heavy counts it.  It holds the
                    active page cache, which the kernel can also take back.
      * reserved_gb the sum of the reservations of the leases of the pool.
      * slots       the sum of their slots.
      * some_s and full_s  the seconds since the start in which some task, or
                    each task, of the group waited for memory (memory.pressure).
    The block writes the samples to a file with one line for each sample and
    with the names of COLUMNS as its first line.

Summary
    use() gives the MemoryUse of the samples: the sample with the most
    process_gb, the largest reservation, the means and the stall time.  A host
    with no control group with a limit gives None and no file.

Complexity: one read of five small files and of the marker of each lease for each sample.

`guard selftest tests.loop.test_memory_use` does the test of the module.
"""

import threading
import time
from collections.abc import Callable
from dataclasses import astuple, dataclass, fields
from pathlib import Path
from types import TracebackType
from typing import Self

from assay.loop import heavy

# The seconds between two samples, and the name of the file of the samples in the logs of a round.
SAMPLE_S = 1.0
FILE_NAME = "memory.tsv"
STAT_FILE = "memory.stat"
PRESSURE_FILE = "memory.pressure"
# The fields of memory.stat of the memory that the kernel cannot take back without swap, and the field that it can.
PROCESS_FIELDS = ("anon", "shmem", "kernel")
TAKEN_BACK_FIELD = "slab_reclaimable"
MICROSECONDS = 1e6


@dataclass(frozen=True, slots=True)
class Sample:
    """One sample of the memory of the control group and of the pool (the samples), at `second` after the start."""

    second: float
    process_gb: float
    budget_gb: float
    reserved_gb: float
    slots: int
    some_s: float
    full_s: float


COLUMNS = tuple(field.name for field in fields(Sample))


@dataclass(frozen=True, slots=True)
class MemoryUse:
    """The summary of the samples of a run (the summary).

    `limit_gb` is the limit of the control group.  `peak` is the sample with the most process_gb.  `most_reserved_gb`
    and `most_budget_gb` are the largest values of their columns, and the means are over all samples.
    """

    limit_gb: float
    samples: int
    peak: Sample
    mean_process_gb: float
    mean_reserved_gb: float
    most_reserved_gb: float
    most_budget_gb: float
    some_s: float
    full_s: float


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


def memory_of(group: Path) -> tuple[float, float]:
    """Return process_gb and budget_gb of a control group (the samples)."""
    stat = group / STAT_FILE
    held = sum(heavy.counter_of(stat, name) for name in PROCESS_FIELDS) - heavy.counter_of(stat, TAKEN_BACK_FIELD)
    current = heavy.cgroup_bytes(group / "memory.current") or 0
    return held / heavy.BYTES_PER_GB, (current - heavy.reclaimable_bytes(group)) / heavy.BYTES_PER_GB


class Sampler:
    """The thread that takes the samples of one run into a file, for the block of a with statement (the samples)."""

    __slots__ = ("_clock", "_group", "_path", "_pool", "_samples", "_stop", "_thread")

    def __init__(
        self,
        path: Path,
        group: Path | None = None,
        pool: heavy.Pool | None = None,
        clock: Callable[[], float] = time.monotonic,
    ) -> None:
        """Keep the file of the samples, the control group and the pool.  None gives those of this process."""
        self._path = path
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
        """Take samples until the stop, and write each one to the file at once."""
        assert self._group is not None
        started = self._clock()
        some_at_start, full_at_start = pressure_seconds(self._group / PRESSURE_FILE)
        self._path.parent.mkdir(parents=True, exist_ok=True)
        with open(self._path, "w", encoding="ascii", buffering=1) as handle:
            handle.write("\t".join(COLUMNS) + "\n")
            while True:
                process_gb, budget_gb = memory_of(self._group)
                markers = heavy.Lease(self._pool, 1, False).markers()
                some_s, full_s = pressure_seconds(self._group / PRESSURE_FILE)
                sample = Sample(
                    round(self._clock() - started, 1),
                    round(process_gb, 2),
                    round(budget_gb, 2),
                    round(sum(marker.reserved_gb for marker in markers), 2),
                    sum(marker.held for marker in markers),
                    round(some_s - some_at_start, 3),
                    round(full_s - full_at_start, 3),
                )
                self._samples.append(sample)
                handle.write("\t".join(map(str, astuple(sample))) + "\n")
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
            max(sample.budget_gb for sample in samples),
            samples[-1].some_s,
            samples[-1].full_s,
        )
