"""The test of the read of the instruction counter and of its stable count (assay.core.meter, a lost count).

`guard selftest tests.core.test_meter` runs the test.  Each case reads a
scripted record of the kernel or counts scripted runs, and writes one line.
Exit 0 when each case holds, else 1.
"""

import os
from collections.abc import Callable, Sequence

from assay.core import meter, testing

# The count of the compile with no instantiation of the probe of check_door_cost.py, and that count with the loss of
# the land run-005084, 0.38 G under its work.
WORK = 4_462_350_476
LOST = WORK - 380_000_000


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


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (record_cases, stable_cases))
