"""The test of the read of the instruction counter and of its stable count (assay.core.meter, a lost count).

`guard selftest tests.core.test_meter` runs the test.  Each case reads a
scripted record of the kernel, counts scripted runs, or counts a run beside
the counters of a different program, and writes one line.  Exit 0 when each
case holds, else 1.
"""

import os
import subprocess
import sys
import tempfile
from collections.abc import Callable, Sequence
from unittest import mock

from assay.core import meter, testing

# The count of the compile with no instantiation of the probe of check_door_cost.py, and that count with the loss of
# the land run-005084, 0.38 G under its work.
WORK = 4_462_350_476
LOST = WORK - 380_000_000
# A run of some hundred million instructions.  The seed of the hashes is fixed, because a random one changes the objects
# of the interpreter, and with them the work of each step of the loop by up to 25 %.  With a fixed seed, 60 runs differ
# by less than 0.1 %.  The option -I ignores the environment, so LOOP takes the other options that it holds.
LOOP = [sys.executable, "-s", "-P", "-S", "-c", "for _ in range(1_000_000): pass"]
LOOP_ENVIRONMENT = {"PYTHONHASHSEED": "0"}
# The least part of the work that a count with no loss holds.  A counter that finds no place counts almost nothing.
LEAST_PART = 0.8
# The counters of the different program.  With the one of the meter they fill the six counters of an EPYC guest, whose
# host keeps one of them.
OTHER_COUNTERS = 5


class RunFailed(Exception):
    """The error of a scripted run that fails."""


def scripted(counts: Sequence[int | None]) -> Callable[[], int | None]:
    """Return a counted run that gives the counts in order, and raises RunFailed for the count -1."""
    remaining = list(counts)

    def count_once() -> int | None:
        """Give the next scripted count."""
        count = remaining.pop(0)
        if count == -1:
            raise RunFailed("the scripted run fails")
        return count

    return count_once


def stable_cases(expect: testing.Expect) -> None:
    """Check the stable count on scripted counts of a lost count, of counts that agree and of runs that fail."""
    tolerance = max(int(WORK * meter.COUNT_AGREEMENT), meter.COUNT_AGREEMENT_FLOOR)
    near = WORK - tolerance
    expect(
        "two counts that agree give the larger one after two runs",
        meter.stable_count(scripted((near, WORK))) == (WORK, (near, WORK)),
    )
    expect(
        "a lost first count gives the work after three runs",
        meter.stable_count(scripted((LOST, WORK, near))) == (WORK, (LOST, WORK, near)),
    )
    expect(
        "a lost count between two runs that agree gives the work",
        meter.stable_count(scripted((WORK, LOST, near))) == (WORK, (WORK, LOST, near)),
    )
    expect(
        "two lost counts in a row that agree give the lost count: the rule does not see two equal losses",
        meter.stable_count(scripted((LOST, LOST + 1))) == (LOST + 1, (LOST, LOST + 1)),
    )
    past = WORK - tolerance - 1
    apart = tuple(WORK - index * 4 * tolerance for index in range(meter.STABLE_COUNT_RUNS))
    small = 386_059_525
    expect(
        "two small counts that differ by the noise of a parse of 0.38 G agree through COUNT_AGREEMENT_FLOOR",
        meter.stable_count(scripted((small - 2_817_619, small))) == (small, (small - 2_817_619, small)),
    )
    count, counts = meter.stable_count(scripted(apart))
    expect("counts that never agree give no count after STABLE_COUNT_RUNS runs", count is None and counts == apart)
    expect(
        "a difference past COUNT_AGREEMENT and past COUNT_AGREEMENT_FLOOR is no agreement, so a third run decides",
        meter.stable_count(scripted((past, WORK, WORK))) == (WORK, (past, WORK, WORK)),
    )
    expect(
        "a host with no exact counter gives no count and no counts", meter.stable_count(scripted((None,))) == (None, ())
    )
    try:
        meter.stable_count(scripted((WORK, -1)))
        is_raised = False
    except RunFailed:
        is_raised = True
    expect("the error of a run that fails reaches the caller", is_raised)


def count_of_record(words: Sequence[int]) -> int | None:
    """Return the count that read_instruction_counter() gives for one record of the kernel, which a pipe holds."""
    reader, writer = os.pipe()
    os.write(writer, b"".join(word.to_bytes(8, "little") for word in words))
    os.close(writer)
    return meter.read_instruction_counter(reader)


def record_cases(expect: testing.Expect) -> None:
    """Check the count of each kind of record: the value, the time that the counter was on, and the time that it ran."""
    expect("a counter that ran for its full time gives its count", count_of_record((WORK, 900, 900)) == WORK)
    expect("a counter that the kernel shared gives no count", count_of_record((WORK, 900, 899)) is None)
    expect("a zero of a counter that ran is a lost count, so it is no count", count_of_record((0, 900, 900)) is None)
    expect("a counter that no process ran under gives no count", count_of_record((0, 0, 0)) is None)
    expect("a short record gives no count", count_of_record((WORK, 900)) is None)


def count_beside(others: int) -> int | None:
    """Return the user instructions of one run of LOOP, with counters of a different program open at the same time.

    Args:
        others: The number of the other counters.  Each one counts the same run, and none is pinned, as the counters
            of a profiler

    Raises:
        RunFailed: If the run does not end with the status 0
    """
    own_flags = meter.PERF_ATTR_FLAGS
    meter.PERF_ATTR_FLAGS = own_flags & ~meter.PERF_PINNED
    try:
        held = [meter.open_instruction_counter() for _ in range(others)]
    finally:
        meter.PERF_ATTR_FLAGS = own_flags
    counter = meter.open_instruction_counter()
    child = os.posix_spawn(LOOP[0], LOOP, LOOP_ENVIRONMENT)
    _, status = os.waitpid(child, 0)
    count = None if counter is None else meter.read_instruction_counter(counter)
    for other in held:
        if other is not None:
            os.close(other)
    if status != 0:
        raise RunFailed(f"the loop ended with the status {status}")
    return count


def crowded_cases(expect: testing.Expect) -> None:
    """Check that a count holds the work of its run beside the counters of a different program (a lost count)."""
    if not meter.host_gives_counter():
        expect("the host gives no counter, so no program can take one", True)
        return
    alone = count_beside(0)
    crowded = count_beside(OTHER_COUNTERS)
    expect(
        f"a count beside {OTHER_COUNTERS} counters of a different program holds the work: {alone} alone and {crowded} "
        f"beside them, at least {LEAST_PART} of it",
        alone is not None and crowded is not None and crowded >= LEAST_PART * alone,
    )


def written_blocks(folder: str, *nodes: int) -> str:
    """Write the free blocks of a host whose nodes have so many free blocks of 4 MiB each, and return the path."""
    path = os.path.join(folder, "buddyinfo")
    small = "90000 80000 70000 60000 50000 40000 30000 20000 10000"
    lines = [f"Node {node}, zone   Normal {small} 0 {count}" for node, count in enumerate(nodes)]
    with open(path, "w", encoding="ascii") as handle:
        handle.write(
            "Node 0, zone      DMA      0      0      0      0      0      0      0      0      1      1      2\n"
        )
        handle.write("\n".join(lines) + "\n")
    return path


def room_cases(expect: testing.Expect) -> None:
    """Check that a compile gets huge pages only on a host whose poorest node has room for them."""
    enough = meter.HUGE_ROOM_BYTES >> 22
    # A process tells in its status file whether it can get huge pages.
    ask = [sys.executable, "-I", "-S", "-c", "print(open('/proc/self/status').read())"]
    waits, defers = "always defer defer+madvise [madvise] never", "always [defer] defer+madvise madvise never"
    with tempfile.TemporaryDirectory() as folder:
        faults = os.path.join(folder, "defrag")
        for name, nodes, mode, has_pages in (
            ("room on each node gives huge pages", (enough, enough), waits, "1"),
            ("a node with only small free blocks gives none", (enough, 0), waits, "0"),
            ("a host whose faults do not wait gives them with no room", (enough, 0), defers, "1"),
            ("the first node with too few blocks gives none", (enough // 2, enough), waits, "0"),
            ("room after a time with no room gives them again", (enough, enough), waits, "1"),
        ):
            with open(faults, "w", encoding="ascii") as handle:
                handle.write(f"{mode}\n")
            blocks = mock.patch.object(meter, "FREE_BLOCKS", written_blocks(folder, *nodes))
            with blocks, mock.patch.object(meter, "HUGE_FAULTS", faults):
                meter.fit_pages()
                status = subprocess.run(ask, capture_output=True, text=True, check=True).stdout
            expect(name, f"THP_enabled:\t{has_pages}\n" in status)
        with mock.patch.object(meter, "FREE_BLOCKS", os.path.join(folder, "no-such-file")):
            expect("a host that does not tell its free blocks has no room", not meter.has_huge_room())
    expect("a call that the kernel does not have gives a negative result", meter.call_kernel(100_000) == -1)


def heap_cases(expect: testing.Expect) -> None:
    """Check the heap of a compiler process on a host with the allocator and on a host without it."""
    with mock.patch.object(meter, "ALLOCATOR", os.devnull):
        preloaded = meter.compiler_environment({"HOME": "/planted"})
        own = meter.compiler_environment({meter.PRELOAD_ENV: "own.so"})
    expect(
        "a host with the allocator preloads it with its settings, and the other variables stay",
        preloaded
        == {
            "HOME": "/planted",
            meter.TUNABLES_ENV: meter.HUGE_HEAP,
            meter.PRELOAD_ENV: os.devnull,
            meter.ALLOCATOR_ENV: meter.ALLOCATOR_SETTINGS,
        },
    )
    expect("a library that the caller preloads stays", own[meter.PRELOAD_ENV] == "own.so")
    with mock.patch.object(meter, "ALLOCATOR", "/planted/no-such-library.so"):
        plain = meter.compiler_environment({})
    expect("a host with no allocator uses glibc with huge pages", plain == {meter.TUNABLES_ENV: meter.HUGE_HEAP})


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(
        __name__.removeprefix("assay."), argv, (record_cases, stable_cases, crowded_cases, room_cases, heap_cases)
    )
