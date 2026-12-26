"""The test of the full rounds of the landing gate (assay.loop.suite).

`guard selftest tests.loop.test_suite` runs the test.  Each case writes one
line.  Exit 0 when each case holds, else 1.

The cases hold each reason of a full round, the state after each kind of a
round, a state that does not read, and the lines of a hole.  sight_cases() of
assay.loop.affected holds which changes a skip sees.
"""

import os
import tempfile
from dataclasses import replace
from pathlib import Path

from assay.core import paths, testing
from assay.loop import database, suite

STATE_TABLES = ("full_round", "landings", "landing_files")
HOST = "a planted host"
NOON = "2026-12-24T12:00:00Z"
EVENING = "2026-12-24T18:00:00Z"
STATE = suite.State(NOON, "f" * 40, HOST)
FIRST = suite.Landing("a" * 40, "Add the first", ("include/first.h",))
SECOND = suite.Landing("b" * 40, "Add the second", ("utils/second.py", "utils/third.py"))


def due_cases(expect: testing.Expect) -> None:
    """Hold each reason of a full round, and the round of the changed tests at the edge of each limit."""
    almost = replace(STATE, landings=(FIRST,) * (suite.FULL_LANDINGS - 1))
    full = replace(STATE, landings=(FIRST,) * suite.FULL_LANDINGS)
    for label, state, now, host, part in (
        ("no record of a full round", None, EVENING, HOST, "no record"),
        (f"{suite.FULL_LANDINGS} landings", full, EVENING, HOST, f"{suite.FULL_LANDINGS} requests landed"),
        ("one day", STATE, "2026-12-25T12:00:00Z", HOST, "after 24 hours"),
        ("a clock before the last full round", STATE, "2026-12-24T11:59:59Z", HOST, "after 24 hours"),
        ("a different host", STATE, EVENING, "a different host", "the host changed"),
    ):
        reason = suite.due_reason(state, now, host)
        expect(f"a round is full for the reason of {label}: {reason}", part in reason)
    expect(
        "a round runs the changed tests one landing and one second before the limits",
        suite.due_reason(almost, "2026-12-25T11:59:59Z", HOST) == "",
    )
    facts = suite.host_facts()
    expect(
        f"the facts of the host name its kernel, and two reads give the same facts: {facts}",
        facts.startswith(os.uname().release) and facts == suite.host_facts(),
    )
    absent = sorted(name for name in suite.DECIDING_FILES if not (paths.REPO_ROOT / name).is_file())
    expect(f"each file that decides a skip is in the tree: {absent}", not absent)


def state_cases(expect: testing.Expect) -> None:
    """Hold the state after each kind of a round, and a state and a round that do not read."""
    with tempfile.TemporaryDirectory(prefix="assay-suite-") as scratch:
        work = Path(scratch)
        logs = work / "logs" / "run-000001"
        changed = suite.Round(False, ("test_a", "test_b"))
        suite.write_round(logs, changed)
        expect("a round reads as it was written", suite.read_round(logs) == changed and changed.kind == "changed")
        fewer = suite.Round(False, ("test_a",))
        suite.write_round(logs, fewer)
        expect(
            "a second round of a run replaces each test that the first one left out", suite.read_round(logs) == fewer
        )
        suite.write_round(logs, changed)
        later = work / "logs" / f"run-{1 + database.KEPT_SAMPLE_RUNS:06d}"
        suite.write_round(later, changed)
        expect(
            "the round of a run goes when it is behind the limit of a later run",
            suite.read_round(logs) is None and suite.read_round(later) == changed,
        )
        with database.opened(work) as connection:
            left = connection.execute("SELECT count(*) FROM suite_left_out").fetchone()[0]
        expect("its tests go too", left == len(changed.left_out))
        suite.write_round(logs, changed)
        said = suite.note_landing(work, logs, (FIRST,), NOON, HOST)
        expect(
            "a round of the changed tests with no full round before it makes no state, so the next round is full",
            said == "" and suite.read_state(work) is None,
        )
        suite.write_round(logs, suite.Round(True, ()))
        suite.note_landing(work, logs, (FIRST, SECOND), NOON, HOST)
        expect(
            "a full round makes a state with the commit of its last request and no landing",
            suite.read_state(work) == suite.State(NOON, SECOND.commit, HOST),
        )
        suite.write_round(logs, changed)
        suite.note_landing(work, logs, (FIRST, SECOND), EVENING, "a later host")
        noted = tuple(replace(item, time=EVENING, left_out=changed.left_out) for item in (FIRST, SECOND))
        expect(
            "a round of the changed tests adds each request of its batch, and it keeps the full round and its host",
            suite.read_state(work) == suite.State(NOON, SECOND.commit, HOST, noted),
        )
        with database.writing(work) as connection:
            connection.execute("UPDATE full_round SET time = ?", (NOON.removesuffix("Z"),))
        expect("a state with a time with no zone reads as no state", suite.read_state(work) is None)
        with database.writing(work) as connection:
            connection.execute("UPDATE full_round SET time = ?", (NOON,))
        silent = work / "logs" / "run-000002"
        said = suite.note_landing(work, silent, (FIRST,), EVENING, HOST)
        expect(
            f"a landed run that does not tell its round removes the state and says so: {said}",
            "the next round is full" in said and suite.read_state(work) is None,
        )
        with database.opened(work) as connection:
            left = [connection.execute(f"SELECT count(*) FROM {name}").fetchone()[0] for name in STATE_TABLES]
        expect("a state that goes leaves no row of its landings", left == [0, 0, 0])
        said = suite.note_landing(work / "absent", logs, (FIRST,), EVENING, HOST)
        expect(f"a state that cannot be written gives a line and no error: {said}", "cannot be written" in said)
        (work / database.FILE_NAME).write_bytes(b"no database\n" * 100)
        expect("a state in a damaged database reads as no state", suite.read_state(work) is None)


def hole_cases(expect: testing.Expect) -> None:
    """Hold the lines of a hole: the test, the files of the round, and only the landings that left the test out."""
    state = replace(STATE, landings=(replace(FIRST, left_out=("test_a",)), replace(SECOND, left_out=("test_b",))))
    lines = suite.hole_lines(state, ("test_b",), ("src/now.cpp",))
    expect(
        f"a hole names itself, the files of the round, and each landing that left it out with its files: {lines}",
        len(lines) == 3
        and lines[0].startswith("test_b is a hole and no usual red test")
        and "src/now.cpp" in lines[1]
        and SECOND.commit[:9] in lines[2]
        and all(part in lines[2] for part in (SECOND.subject, *SECOND.changed)),
    )
    many = tuple(f"include/part_{index}.h" for index in range(suite.SHOWN_FILES + 3))
    lines = suite.hole_lines(None, ("test_a",), many)
    expect(
        "a hole with no state has no landing, and a long list of files ends with the count of the others",
        len(lines) == 2 and lines[1].endswith("and 3 more"),
    )
    expect("a round with no hole gives no line", suite.hole_lines(state, (), ("src/now.cpp",)) == [])


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (due_cases, state_cases, hole_cases))
