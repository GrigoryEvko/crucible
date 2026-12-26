"""The test of the memory of a run of the gate (assay.loop.memory_use), on planted control groups and a planted pool.

`guard selftest tests.loop.test_memory_use` runs the test.  A planted clock
and a planted period give the samples, so no case waits for a time.  Exit 0
when each case holds, else 1.
"""

import dataclasses
import json
import os
import sys
import tempfile
import threading
from pathlib import Path
from unittest import mock

from assay.core import testing
from assay.loop import database, heavy, memory_use

GIB = heavy.BYTES_PER_GB


def plant_group(group: Path, limit_gb: int | None, *, anon_gb: int = 1, stall_us: int = 0, highs: int = 0) -> Path:
    """Write the files of a control group: its limit, its memory with a page cache of 9 GB, its stalls and events."""
    group.mkdir(parents=True, exist_ok=True)
    limit = "max" if limit_gb is None else str(limit_gb * GIB)
    texts = {
        "memory.high": limit,
        "memory.max": "max",
        "memory.current": str((anon_gb + 1 + 9) * GIB),
        "memory.stat": f"anon {anon_gb * GIB}\nshmem 0\nkernel {GIB}\nslab_reclaimable {GIB // 2}\n"
        f"inactive_file {6 * GIB}\nactive_file {3 * GIB}\n",
        "memory.pressure": f"some avg10=0.00 avg60=0.00 avg300=0.00 total={stall_us * 2}\n"
        f"full avg10=0.00 avg60=0.00 avg300=0.00 total={stall_us}\n",
        "memory.events": f"low 0\nhigh {highs}\nmax 0\n",
    }
    for name, text in texts.items():
        (group / name).write_text(text, encoding="ascii")
    return group


def group_cases(expect: testing.Expect, scratch: Path) -> None:
    """Hold the group with the smallest limit, the two readings of its memory, and a pressure file with no lines."""
    inner, middle, outer = (
        plant_group(scratch / "outer" / "middle" / "inner", None),
        plant_group(scratch / "outer" / "middle", 20),
        plant_group(scratch / "outer", 40),
    )
    expect(
        "the samples read the group of the chain with the smallest limit",
        memory_use.limited_group([inner, middle, outer]) == middle and memory_use.limited_group([inner]) is None,
    )
    expect(
        "the process memory holds no page cache and no slab that the kernel takes back, the budget holds the active "
        f"page cache, and the whole holds each page: {memory_use.memory_of(middle)}",
        memory_use.memory_of(middle) == (1.5, 5.0, 11.0),
    )
    expect(
        "a pressure file that is not there gives no stall",
        memory_use.pressure_seconds(scratch / "absent") == (0.0, 0.0),
    )


def outside_cases(expect: testing.Expect, scratch: Path) -> None:
    """Hold the memory outside the pool on planted processes: the holder 10 of a lease, its two descendants, and others.

    The process 21 has no anonymous memory, as an ended process, and the process 22 ends before the read.
    """
    group, processes = scratch / "slice", scratch / "processes"
    planted = {10: (1, 1), 11: (10, 2), 12: (11, 4), 20: (1, 8), 21: (20, None)}
    for number, (parent, gigabytes) in planted.items():
        (processes / str(number)).mkdir(parents=True)
        memory = "" if gigabytes is None else f"RssAnon:\t{gigabytes * GIB // 1024:>8} kB\n"
        text = f"Name:\tplanted\nPid:\t{number}\nPPid:\t{parent}\n{memory}RssFile:\t     100 kB\n"
        (processes / str(number) / "status").write_text(text, encoding="ascii")
    for directory, numbers in ((group, "10\n20\n"), (group / "inner", "11\n12\n21\n22\n")):
        directory.mkdir()
        (directory / "cgroup.procs").write_text(numbers, encoding="ascii")
    expect(
        "the memory outside the pool holds no holder of a lease and no descendant of one, also in an inner group",
        memory_use.outside_of(group, frozenset({10}), processes) == 8.0,
    )
    expect(
        "with no lease, each process of the group is outside",
        memory_use.outside_of(group, frozenset(), processes) == 15.0,
    )
    pool = heavy.Pool(scratch / "held", 4)
    lease = heavy.Lease(pool, 1, False)
    lease.register()
    try:
        holders = memory_use.lease_holders(pool)
    finally:
        lease.close()
    expect("the marker of a lease names the process that holds it", holders == {os.getpid()})
    expect("a pool with no lease has no holder", memory_use.lease_holders(pool) == frozenset())


def sampler_cases(expect: testing.Expect, scratch: Path) -> None:
    """Hold the samples of a run with a lease of the pool, their rows and their summary."""
    group = plant_group(scratch / "group", 100, anon_gb=2, stall_us=1_000_000, highs=7)
    pool = heavy.Pool(scratch / "pool", 8)
    logs = scratch / "logs" / "run-000004"
    # The wait after a sample changes the group for the next one, and the wait after the third one ends the samples.
    later = [
        lambda: plant_group(group, 100, anon_gb=30, stall_us=1_500_000, highs=9),
        lambda: plant_group(group, 100, anon_gb=3, stall_us=2_000_000, highs=12),
    ]
    seconds = iter(range(10))

    def wait(_event: threading.Event, _timeout: float | None = None) -> bool:
        """Change the group, or tell that the run ends."""
        if not later:
            return True
        later.pop(0)()
        return False

    lease = heavy.Lease(pool, 4, False, gb_per_job=2.0)
    lease.register()
    try:
        lease.take(3)
        lease.mark()
        with (
            mock.patch.object(threading.Event, "wait", wait),
            mock.patch.object(memory_use, "outside_of", side_effect=[1.5, 1.0, 4.0]),
        ):
            sampler = memory_use.Sampler(logs, group, pool, clock=lambda: float(next(seconds)))
            sampler._run()
    finally:
        lease.close()
    use = sampler.use()
    peak = memory_use.Sample(2.0, 30.5, 1.0, 34.0, 40.0, 6.0, 3, 1.0, 0.5, 2)
    expect(f"the peak is the sample with the most process memory: {use}", use is not None and use.peak == peak)
    expect(
        "the summary holds the limit, the count, the means, the largest values and the stalls of the run",
        use is not None
        and (use.limit_gb, use.samples, use.mean_process_gb, use.mean_reserved_gb) == (100.0, 3, 12.2, 6.0)
        and (use.most_reserved_gb, use.most_budget_gb, use.some_s, use.full_s) == (6.0, 34.0, 2.0, 1.0)
        and (use.start_outside_gb, use.most_outside_gb, use.most_whole_gb, use.high_events) == (1.5, 4.0, 40.0, 5),
    )
    with database.opened(scratch) as connection:
        rows = list(connection.execute(f"SELECT run, {', '.join(memory_use.COLUMNS)} FROM memory_samples"))
    expect(
        "the database holds one row for each sample, with the number of the run",
        len(rows) == 3 and rows[1] == (4, *dataclasses.astuple(peak)),
    )
    expect(
        "the record of a round can hold the summary as JSON",
        use is not None and json.loads(json.dumps(dataclasses.asdict(use)))["peak"]["slots"] == 3,
    )


def block_cases(expect: testing.Expect, scratch: Path) -> None:
    """Hold the block: at least one sample, no thread after it, no database, and no sample on a host with no limit."""
    group = plant_group(scratch / "block", 100)
    logs = scratch / "logs" / "run-000005"
    with memory_use.Sampler(logs, group, heavy.Pool(scratch / "empty", 8)) as sampler:
        pass
    use = sampler.use()
    is_ended = all(thread.name != "memory-use" for thread in threading.enumerate())
    expect("a block with no time still gives one sample, and its thread ends with it", use is not None and is_ended)
    unwritten = scratch / "absent" / "logs" / "run-000006"

    def block() -> memory_use.MemoryUse | None:
        """Take the samples of a run whose work directory is not there."""
        with memory_use.Sampler(unwritten, group, heavy.Pool(scratch / "empty", 8)) as inner:
            pass
        return inner.use()

    use, printed = testing.captured(block)
    expect(
        f"a database that cannot be opened gives one line, and the samples stay in memory: {printed}",
        use is not None and use.samples == 1 and printed.count("not in the database") == 1,
    )
    alone = scratch / "alone"
    alone.mkdir()
    with (
        mock.patch.object(heavy, "cgroup_chain", return_value=[]),
        memory_use.Sampler(alone / "logs" / "run-000007") as sampler,
    ):
        pass
    expect("a host with no control group with a limit gives no summary", sampler.use() is None)
    expect("such a host gets no database", not list(alone.iterdir()))


def cases(expect: testing.Expect) -> None:
    """Run the cases in one scratch directory."""
    with tempfile.TemporaryDirectory(prefix="test-memory-use-") as scratch:
        group_cases(expect, Path(scratch))
        outside_cases(expect, Path(scratch))
        sampler_cases(expect, Path(scratch))
        block_cases(expect, Path(scratch))


def main(argv: list[str]) -> int:
    """Run the cases, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (cases,))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
