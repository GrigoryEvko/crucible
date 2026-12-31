"""The test of the L3 groups of a claim, and of what ran beside a run (assay.loop.bench_groups).

`guard selftest tests.loop.test_bench_groups` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.

The claims themselves have their cases in the self-test of assay.loop.bench.
"""

import dataclasses
import fcntl
import os
import tempfile
import time
from pathlib import Path

from assay.core import testing
from assay.loop import bench_compare, bench_groups, bench_record
from assay.loop.bench_groups import Share

GROUP_A = tuple(range(224, 240, 2))
GROUP_B = tuple(range(240, 256, 2))
WHOLE = (GROUP_A, GROUP_B)
HOST = bench_record.host_name()


def record_of(name: str, cores: tuple[int, ...], share: str = "", host: str = HOST) -> bench_record.RunRecord:
    """Return the record of a run with no report."""
    return bench_record.RunRecord(name, "bench_a", "/tree", "abc", "def", host, cores, {}, 1.0, 0, (), (), share=share)


def pool_cases(expect: testing.Expect) -> None:
    """Hold which cores a claim that is alone tries and holds."""
    expect(
        "a claim of two cores has one pool for each group",
        bench_groups.alone_pools(WHOLE, 2, set()) == (WHOLE, False),
    )
    expect(
        "a claim of nine cores takes both groups",
        bench_groups.alone_pools(WHOLE, 9, set()) == (((*GROUP_A, *GROUP_B),), True),
    )
    three = (GROUP_A[:2], GROUP_B, (300, 302, 304))
    expect(
        "a claim that spans takes the fewest groups, the largest first, and leaves the others free",
        bench_groups.alone_pools(three, 10, set()) == (((*GROUP_B, 300, 302, 304),), True),
    )
    expect(
        "a group whose probes leave too few cores is no pool",
        bench_groups.alone_pools(WHOLE, 8, {224}) == ((GROUP_B,), False),
    )
    expect("no pool fits more cores than the host has", bench_groups.alone_pools(WHOLE, 17, set()) == ((), True))
    expect(
        "a claim holds each reserved core of its groups, also a core that is out of the claims",
        bench_groups.fence_of((226, 228), WHOLE) == GROUP_A
        and bench_groups.fence_of((226, 240), WHOLE) == (*GROUP_A, *GROUP_B),
    )


def part_cases(expect: testing.Expect) -> None:
    """Hold how the benches of one turn share a claim."""
    order = (*GROUP_B, *GROUP_A)
    parts = bench_groups.parts_of((1, 6, 2, 6), order, WHOLE)
    expect(
        f"the largest bench takes its cores first, and the small ones fill the groups: {parts}",
        parts == [(252,), GROUP_A[:6], (236, 238), GROUP_B[:6]],
    )
    expect(
        "a bench larger than each group spans them, and the next one takes the rest",
        bench_groups.parts_of((9, 7), order, WHOLE) == [(*GROUP_A, 240), GROUP_B[1:]],
    )
    expect(
        "a bench that finds too few free cores gets none",
        bench_groups.parts_of((9, 8), order, WHOLE) == [(*GROUP_A, 240), None],
    )


def beside_cases(expect: testing.Expect) -> None:
    """Hold what the record of a run says about the runs and the claims beside it."""
    with tempfile.TemporaryDirectory(prefix="test-bench-groups-") as directory:
        records, locks = Path(directory, "runs"), Path(directory, "locks")
        locks.mkdir()
        # A write of a record removes the ones older than RECORD_DAYS, so the planted times stand near now.
        started = time.time() - 50.0
        for name, cores, host, age_s in (
            ("before", (230, 232), HOST, 100.0),
            ("inside", (230, 232), HOST, -1.0),
            ("other-group", (240,), HOST, -1.0),
            ("other-host", (230,), "elsewhere", -1.0),
        ):
            path = bench_record.written(record_of(name, cores, Share.SHARED.value, host), records)
            os.utime(path, (started - age_s, started - age_s))
        held: dict[int, int] = {}
        for core in (234, 236, 238):
            held[core] = os.open(locks / f"cpu{core}.lock", os.O_RDWR | os.O_CREAT | os.O_APPEND, 0o644)
            fcntl.flock(held[core], fcntl.LOCK_EX)
        text = bench_groups.holder_text((234, 236), Share.SHARED, "bench_b --long")
        for _ in range(2):
            bench_groups.write_holder(held[234], text)
            bench_groups.write_holder(held[236], text)
        found = bench_groups.beside(locks, records, (224, 226), GROUP_A, started)
        expect(
            f"the record names the run that ended meanwhile, the claim that still runs, and a claim with no text: {found}",
            found
            == (
                "bench_a with cpu230,232, shared: inside",
                f"pid {os.getpid()} with cpu234,236, shared: bench_b --long, still running",
                "a claim of an older tree with cpu238, still running",
            ),
        )
        expect(
            "a claim that is alone has nothing beside it",
            bench_groups.beside(locks, records, GROUP_A, GROUP_A, started) == (),
        )
        for descriptor in held.values():
            os.close(descriptor)
        expect(
            "a claim that ended leaves its text and no claim",
            bench_groups.holders_beside(locks, GROUP_A) == [],
        )


def record_cases(expect: testing.Expect) -> None:
    """Hold that no number of a shared run is of record."""
    fields: dict[str, float | str] = {"name": "push", "p50": 10.0, "p99": 12.0, "max": 20.0, "cv": 0.01}
    alone = dataclasses.replace(record_of("one", (224,), Share.ALONE.value), reports=(fields,))
    shared = dataclasses.replace(
        alone,
        run="two",
        share=Share.SHARED.value,
        beside=("bench_b with cpu226",),
        spread=("slots 0-7 on cpu224", "slots 8 on cpu240"),
    )
    expect("the verdict of a run that is alone is valid", alone.verdict() == "valid")
    expect(f"the verdict of a shared run says so: {shared.verdict()}", shared.verdict() == bench_record.SHARED_VERDICT)
    status, lines = bench_compare.compared(alone, shared)
    expect(
        f"a compare refuses a shared run and names it: {lines[0]}",
        status == 1 and "in the run B (two), the claim shared its L3 groups" in lines[0],
    )
    rounds = bench_record.rounds_record((shared,), 1, "bench_a", 0.0)
    expect(
        "the first line of the rounds of a shared claim says so",
        bench_record.SHARED_VERDICT in bench_record.rounds_lines(rounds)[1][0],
    )
    with tempfile.TemporaryDirectory(prefix="test-bench-groups-") as directory:
        path = bench_record.written(shared, Path(directory))
        found = bench_record.read_record(str(path))
        expect("the record reads back with its share, what ran beside and its spread", found == shared)


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (pool_cases, part_cases, beside_cases, record_cases),
    )
