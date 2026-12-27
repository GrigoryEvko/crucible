"""The test of the record of the cells of a program (assay.core.cells): the line, the record and its refusals.

`guard selftest tests.core.test_cells` runs the test.  Each case writes one
line, in a scratch build directory.  Exit 0 when each case holds, else 1.
"""

import json
import tempfile
from collections.abc import Callable
from functools import partial
from pathlib import Path

from assay.core import cache, cells, testing

SUITE = cells.ALLOC
CELL = "phase/4MiB/256MiB/1t"
LINE: dict[str, object] = {
    "cell": CELL,
    "family": "phase",
    "host": "plain",
    "memory": {"peak": 268447744, "held_0s": 268447744},
    "work": {"faults": 65539, "round_instructions": 86855.81},
}
RECORD = cells.Cells(
    program="0" * 64,
    runs=3,
    values={CELL: {"memory.peak": (4096, 4096, 8192), "work.take-instructions": (28.0, 28.5)}},
    notes={CELL: ("the host took the counter away",)},
    skipped={"mix/8MiB/256MiB/1t": "the host has less free memory than the cell takes"},
    failed={"arena/4KiB/256MiB/1t": "the program ends with -6"},
)


def refusal_of(action: Callable[[], object]) -> str:
    """Return the message of the CellError of an action, or an empty text when the action refuses nothing."""
    try:
        action()
    except cells.CellError as problem:
        return str(problem)
    return ""


def line_cases(expect: testing.Expect) -> None:
    """Check that a line gives its values by kind, and that each wrong line is refused (a kind)."""
    expect(
        "a line gives each value by its group and its field, with a hyphen for each underscore",
        cells.parse_line(json.dumps(LINE), CELL, SUITE)
        == {
            "memory.peak": 268447744,
            "memory.held-0s": 268447744,
            "work.faults": 65539,
            "work.round-instructions": 86855.81,
        },
    )
    empty = json.dumps({**LINE, "memory": {}, "work": {}})
    expect("a line with no value reads, and it gives no kind", cells.parse_line(empty, CELL, SUITE) == {})
    expect(
        "a cell that holds only the fact of the host is empty",
        cells.is_empty({cells.COMPACTED: (0, 0)}) and not cells.is_empty(RECORD.values[CELL]),
    )
    wrong: dict[str, tuple[str, str]] = {
        "a text that is no JSON": ("{", "not one line of JSON"),
        "no output": ("", "not one line of JSON"),
        "two lines of JSON": (json.dumps(LINE) + "\n" + json.dumps(LINE), "not one line of JSON"),
        "a line of a different cell": (json.dumps({**LINE, "cell": "mix/8MiB/256MiB/1t"}), "names the cell"),
        "a line that is no object": ("[]", "is no object"),
        "a line without the group work": (json.dumps({**LINE, "work": None}), "the part work is no object"),
        "a line with a group of a different suite": (
            json.dumps({**LINE, "code": {"instructions": 300}}),
            "holds the part code, and the suite alloc has no such group",
        ),
        "a negative value": (json.dumps({**LINE, "work": {"faults": -1}}), "finite number of 0 or more"),
        "a value that is no number": (json.dumps({**LINE, "work": {"faults": "3"}}), "finite number of 0 or more"),
        "a value that is a truth value": (json.dumps({**LINE, "work": {"faults": True}}), "finite number of 0 or more"),
        "a value that is not finite": (json.dumps({**LINE, "work": {"faults": 1e999}}), "finite number of 0 or more"),
    }
    for name, (text, message) in wrong.items():
        expect(f"parse_line() refuses {name}", message in refusal_of(partial(cells.parse_line, text, CELL, SUITE)))


def record_cases(expect: testing.Expect) -> None:
    """Check the write and the read of a record, and the three states of a cell (the states of a cell)."""
    with tempfile.TemporaryDirectory() as scratch:
        build = Path(scratch)
        expect("a build with no record gives None", cells.read_record(build, SUITE) is None)
        cells.write_record(build, RECORD, SUITE)
        found = cells.read_record(build, SUITE)
        expect("a record reads as it was written, with each state and each note", found == RECORD)
        expect("a write leaves only the record", [path.name for path in build.iterdir()] == [SUITE.record])
        program = build / "program"
        program.write_bytes(b"abc")
        expect(
            "the digest of the program is the SHA-256 of its file",
            cells.digest_of(program) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        )
        twice = cells.Cells("0" * 64, 3, RECORD.values, failed={CELL: "the program ends with 1"})
        expect(
            "a cell in two states is refused",
            "in two states" in refusal_of(lambda: cells.write_record(build, twice, SUITE)),
        )
        unnamed = cells.Cells("0" * 64, 3, {"phase 4MiB": {"memory.peak": (1,)}})
        expect(
            "a name with a blank is refused",
            "holds a character other than" in refusal_of(lambda: cells.write_record(build, unnamed, SUITE)),
        )
        expect("a refused write keeps the earlier record", cells.read_record(build, SUITE) == RECORD)


def suite_cases(expect: testing.Expect) -> None:
    """Check that no two suites share a file, a store, a rule or a kind of a line (the suites)."""
    own = {
        "the program": [str(suite.program) for suite in cells.SUITES],
        "the record": [suite.record for suite in cells.SUITES],
        "the store": [suite.store for suite in cells.SUITES],
        "the rule": [rule for suite in cells.SUITES for rule in suite.rules],
    }
    for name, held in own.items():
        expect(f"{name} of each suite is its own", len(set(held)) == len(held))
    expect("each store of a suite has its limit", all(suite.store in cache.LIMITS for suite in cells.SUITES))
    door = {"cell": CELL, "work": {"call_instructions": 9.5}, "code": {"instructions": 300}}
    found = cells.parse_line(json.dumps(door), CELL, cells.DOOR)
    expect(
        "a line gives the values of the groups of its suite",
        found == {"work.call-instructions": 9.5, "code.instructions": 300},
    )
    message = refusal_of(lambda: cells.parse_line(json.dumps(door), CELL, SUITE))
    expect("a line of a different suite is refused", "the suite alloc has no such group" in message)
    with tempfile.TemporaryDirectory() as scratch:
        build = Path(scratch)
        for suite in cells.SUITES:
            cells.write_record(build, RECORD, suite)
        cells.record_path(build, SUITE).unlink()
        expect("the record of a suite is no record of another", cells.read_record(build, SUITE) is None)
        expect("the record of the other suite stays", cells.read_record(build, cells.DOOR) == RECORD)


def kept_cases(expect: testing.Expect) -> None:
    """Check which cells agree with a kept record, and which values a record keeps (the kept record, an exact loss)."""
    whole: cells.Kinds = {
        "memory.peak": (4096, 4096, 4096),
        cells.FAULTS: (100, 100, 100),
        "work.take-instructions": (1000, 1001, 1002),
        cells.COMPACTED: (0, 0, 0),
    }
    kept = cells.Cells("0" * 64, 3, {"a": whole})
    take = "work.take-instructions"
    rows = {"memory.peak": {"a": 4096.0}, cells.FAULTS: {"a": 100.0}, take: {"a": 1000.0}}
    # The change of the one run, the change of the rows, and the answer.
    changes: dict[str, tuple[cells.Kinds, dict[str, float], bool]] = {
        "the same values": ({}, {}, True),
        "a take in the noise of the kept one and at its row": ({take: (1000.5,)}, {}, True),
        "a take one above its row": ({take: (1001,)}, {}, False),
        "a take at its row, and a kept one that is one above it": ({take: (999,)}, {take: 999.0}, False),
        "a take below its noise": ({take: (990,)}, {}, False),
        "a take above its noise": ({take: (1004,)}, {take: 1004.0}, False),
        "page faults in both noises": ({cells.FAULTS: (104,), cells.COMPACTED: (32,)}, {}, True),
        "page faults above the noise of the kept ones": ({cells.FAULTS: (105,)}, {cells.FAULTS: 104.0}, False),
        "page faults in the noise of the kept ones, above the noise of the row": (
            {cells.FAULTS: (104,)},
            {cells.FAULTS: 99.0},
            False,
        ),
        "one byte more": ({"memory.peak": (4097,)}, {"memory.peak": 4097.0}, False),
        "one byte less": ({"memory.peak": (4095,)}, {}, False),
        "a new kind": ({"memory.held-0s": (0,)}, {}, False),
    }
    for name, (change, row, is_agreed) in changes.items():
        one = cells.Cells("1" * 64, 3, {"a": {**{kind: runs[:1] for kind, runs in whole.items()}, **change}})
        limits = {**rows, **{kind: {"a": value} for kind, value in row.items()}}
        agreed = cells.agreeing_cells(one, kept, limits)
        expect(f"a cell with {name} agrees: {is_agreed}", (agreed == {"a"}) == is_agreed)
    same = cells.Cells("1" * 64, 3, {"a": whole})
    for kind in rows:
        less = {name: values for name, values in rows.items() if name != kind}
        expect(f"a cell with no row of {kind} does not agree", not cells.agreeing_cells(same, kept, less))
    absent = cells.Cells("1" * 64, 3, {"a": {"memory.peak": (4096,)}, "b": whole})
    expect("a cell with a kind less, and a new cell, do not agree", not cells.agreeing_cells(absent, kept, rows))
    now = cells.Cells("1" * 64, 3, {"a": {"memory.peak": (4096,)}, "b": {"memory.peak": (1,)}})
    joined = cells.with_kept(now, kept, {"a"})
    expect(
        "with_kept() gives the named cells the kept runs, and it keeps the program and the other cells",
        joined.values == {"a": whole, "b": {"memory.peak": (1,)}} and joined.program == now.program,
    )
    earlier = cells.Cells("1" * 64, 3, {"a": {"memory.peak": (4096, 8192), cells.FAULTS: (300,)}, "c": whole})
    found = cells.with_earlier_losses(cells.Cells("1" * 64, 3, {"a": whole}), earlier)
    expect(
        "an earlier exact loss stays in the record, and an earlier value with noise does not",
        found.values == {"a": {**whole, "memory.peak": (4096, 4096, 4096, 8192)}},
    )
    expect("a smaller earlier value changes nothing", cells.with_earlier_losses(found, kept) == found)


def refusal_cases(expect: testing.Expect) -> None:
    """Check that a record with a wrong part is refused, and that no wrong part reads as an empty one."""
    with tempfile.TemporaryDirectory() as scratch:
        build = Path(scratch)
        cells.write_record(build, RECORD, SUITE)
        path = cells.record_path(build, SUITE)
        whole = json.loads(path.read_text(encoding="utf-8"))
        wrong: dict[str, tuple[dict[str, object], str]] = {
            "a different format": ({"format": 2}, "format 1"),
            "no digest of the program": ({"program": None}, "no digest of its program"),
            "no run": ({"runs": 0}, "no count of its runs"),
            "no part cells": ({"cells": None}, "the part cells is no object"),
            "no part failed": ({"failed": None}, "the part failed is no object"),
            "a skipped cell with no reason": ({"skipped": {CELL: None}}, "holds no text"),
            "notes that are no list": ({"notes": {CELL: "text"}}, "no list of texts"),
            "a cell with no kind": ({"cells": {CELL: {}}}, "holds no kind"),
            "a kind with no value": ({"cells": {CELL: {"memory.peak": []}}}, "one value for each run"),
            "a value that is no number": ({"cells": {CELL: {"memory.peak": [None]}}}, "finite number of 0 or more"),
        }
        for name, (change, message) in wrong.items():
            path.write_text(json.dumps({**whole, **change}), encoding="utf-8")
            expect(f"read_record() refuses {name}", message in refusal_of(lambda: cells.read_record(build, SUITE)))
        path.write_text("{", encoding="utf-8")
        message = refusal_of(lambda: cells.read_record(build, SUITE))
        expect("read_record() refuses a damaged file", "cannot be read" in message)


def main(argv: list[str]) -> int:
    """Run the cases (assay.core.testing)."""
    groups = [line_cases, record_cases, suite_cases, kept_cases, refusal_cases]
    return testing.run("tests.core.test_cells", argv, groups)
