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
            "a kind with no value": ({"cells": {CELL: {"memory.peak": []}}}, "1 to 3 runs"),
            "a kind with more values than runs": ({"cells": {CELL: {"memory.peak": [1, 1, 1, 1]}}}, "1 to 3 runs"),
            "a value that is no number": ({"cells": {CELL: {"memory.peak": [None]}}}, "finite number of 0 or more"),
        }
        for name, (change, message) in wrong.items():
            path.write_text(json.dumps({**whole, **change}), encoding="utf-8")
            expect(f"read_record() refuses {name}", message in refusal_of(lambda: cells.read_record(build)))
        path.write_text("{", encoding="utf-8")
        expect("read_record() refuses a damaged file", "cannot be read" in refusal_of(lambda: cells.read_record(build)))


def main(argv: list[str]) -> int:
    """Run the cases (assay.core.testing)."""
    return testing.run("tests.core.test_cells", argv, [line_cases, record_cases, refusal_cases])
