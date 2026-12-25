"""The test of the record of the cells of the allocator (assay.core.cells): the line, the record and its refusals.

`guard selftest tests.core.test_cells` runs the test.  Each case writes one
line, in a scratch build directory.  Exit 0 when each case holds, else 1.
"""

import json
import tempfile
from collections.abc import Callable
from functools import partial
from pathlib import Path

from assay.core import cells, testing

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
        cells.parse_line(json.dumps(LINE), CELL)
        == {
            "memory.peak": 268447744,
            "memory.held-0s": 268447744,
            "work.faults": 65539,
            "work.round-instructions": 86855.81,
        },
    )
    wrong: dict[str, tuple[str, str]] = {
        "a text that is no JSON": ("{", "not one line of JSON"),
        "no output": ("", "not one line of JSON"),
        "two lines of JSON": (json.dumps(LINE) + "\n" + json.dumps(LINE), "not one line of JSON"),
        "a line of a different cell": (json.dumps({**LINE, "cell": "mix/8MiB/256MiB/1t"}), "names the cell"),
        "a line that is no object": ("[]", "is no object"),
        "a line without the group work": (json.dumps({**LINE, "work": None}), "the part work is no object"),
        "a line with no value": (json.dumps({**LINE, "memory": {}, "work": {}}), "holds no value"),
        "a negative value": (json.dumps({**LINE, "work": {"faults": -1}}), "finite number of 0 or more"),
        "a value that is no number": (json.dumps({**LINE, "work": {"faults": "3"}}), "finite number of 0 or more"),
        "a value that is a truth value": (json.dumps({**LINE, "work": {"faults": True}}), "finite number of 0 or more"),
        "a value that is not finite": (json.dumps({**LINE, "work": {"faults": 1e999}}), "finite number of 0 or more"),
    }
    for name, (text, message) in wrong.items():
        expect(f"parse_line() refuses {name}", message in refusal_of(partial(cells.parse_line, text, CELL)))


def record_cases(expect: testing.Expect) -> None:
    """Check the write and the read of a record, and the three states of a cell (the states of a cell)."""
    with tempfile.TemporaryDirectory() as scratch:
        build = Path(scratch)
        expect("a build with no record gives None", cells.read_record(build) is None)
        cells.write_record(build, RECORD)
        expect("a record reads as it was written, with each state and each note", cells.read_record(build) == RECORD)
        expect("a write leaves only the record", [path.name for path in build.iterdir()] == [cells.RECORD_FILE])
        program = build / "program"
        program.write_bytes(b"abc")
        expect(
            "the digest of the program is the SHA-256 of its file",
            cells.digest_of(program) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        )
        twice = cells.Cells("0" * 64, 3, RECORD.values, failed={CELL: "the program ends with 1"})
        expect(
            "a cell in two states is refused", "in two states" in refusal_of(lambda: cells.write_record(build, twice))
        )
        unnamed = cells.Cells("0" * 64, 3, {"phase 4MiB": {"memory.peak": (1,)}})
        expect(
            "a name with a blank is refused",
            "holds a character other than" in refusal_of(lambda: cells.write_record(build, unnamed)),
        )
        expect("a refused write keeps the earlier record", cells.read_record(build) == RECORD)


def kept_cases(expect: testing.Expect) -> None:
    """Check which cells agree with a kept record, and which values a record keeps (the kept record, an exact loss)."""
    whole: cells.Kinds = {
        "memory.peak": (4096, 4096, 4096),
        cells.FAULTS: (100, 100, 100),
        "work.take-instructions": (1000, 1001, 1002),
        cells.COMPACTED: (0, 0, 0),
    }
    kept = cells.Cells("0" * 64, 3, {"a": whole})
    changes: dict[str, tuple[cells.Kinds, bool]] = {
        "the same values": ({}, True),
        "a take in its noise": ({"work.take-instructions": (1003,)}, True),
        "a take below its noise": ({"work.take-instructions": (990,)}, False),
        "a take above its noise": ({"work.take-instructions": (1004,)}, False),
        "page faults in their noise": ({cells.FAULTS: (104,), cells.COMPACTED: (32,)}, True),
        "page faults above their noise": ({cells.FAULTS: (105,)}, False),
        "one byte more": ({"memory.peak": (4097,)}, False),
        "one byte less": ({"memory.peak": (4095,)}, False),
        "a new kind": ({"memory.held-0s": (0,)}, False),
    }
    for name, (change, is_agreed) in changes.items():
        one = cells.Cells("1" * 64, 3, {"a": {**{kind: runs[:1] for kind, runs in whole.items()}, **change}})
        expect(f"a cell with {name} agrees: {is_agreed}", (cells.agreeing_cells(one, kept) == {"a"}) == is_agreed)
    absent = cells.Cells("1" * 64, 3, {"a": {"memory.peak": (4096,)}, "b": whole})
    expect("a cell with a kind less, and a new cell, do not agree", not cells.agreeing_cells(absent, kept))
    many = cells.COSTS["work.take-instructions"].many
    before = cells.Cells("0" * 64, 3, {str(number): {"work.take-instructions": (28, 28, 28)} for number in range(many)})
    for count in (many - 1, many):
        values = {str(number): {"work.take-instructions": (29 if number < count else 28,)} for number in range(many)}
        agreed = cells.agreeing_cells(cells.Cells("1" * 64, 3, values), before)
        left = many if count < many else 0
        expect(f"with one instruction more in {count} cells, {left} of {many} cells agree", len(agreed) == left)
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
        cells.write_record(build, RECORD)
        path = cells.record_path(build)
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
            expect(f"read_record() refuses {name}", message in refusal_of(lambda: cells.read_record(build)))
        path.write_text("{", encoding="utf-8")
        expect("read_record() refuses a damaged file", "cannot be read" in refusal_of(lambda: cells.read_record(build)))


def main(argv: list[str]) -> int:
    """Run the cases (assay.core.testing)."""
    return testing.run("tests.core.test_cells", argv, [line_cases, record_cases, kept_cases, refusal_cases])
