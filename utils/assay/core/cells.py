"""cells — the record of the measured cells of the allocator in one build.

The program bench_alloc_cells measures one cell in each call, and it gives
one line of JSON.  `loop cells BUILD_DIR` (assay.loop.cells) runs each cell
some times, and it writes one file, BUILD_DIR/alloc-cells.json.

Record
    {"format": 1,
     "program": SHA256,
     "runs": COUNT,
     "cells": {CELL: {KIND: [VALUE, ...]}},
     "notes": {CELL: [LINE, ...]},
     "skipped": {CELL: REASON},
     "failed": {CELL: REASON}}

    `program` is the digest of the file of the program.  A reader compares it
    with the program of the build, so it never judges the values of an
    earlier program.  `runs` is the least count of the runs of each cell.  A
    cell that ran again has more (the page faults).

A cell is in one of three states
    measured   `cells` holds its values, one for each run.  A smaller value is
               better in each kind
    skipped    the host cannot give the condition of the cell, such as large
               pages on request.  `skipped` holds the reason of the program
    failed     a run of the program failed, or its output does not read.
               `failed` holds the reason.  A cell with one failed run has no
               value, because a value beside a failure proves nothing

An absent kind
    A run of a measured cell can leave a kind out, such as the instructions
    when the host takes the counter away.  The list of the kind is then
    shorter than the others, and a kind that no run gave has no list.  `notes`
    holds the lines that the program wrote to its standard error in these
    runs, and they give the reason.

The page faults
    The kernel moves pages of a process when it compacts the memory of the
    host.  A touch of a page on its way gives one page fault more, so a run
    beside a compaction can count some faults that are not its own.  Three
    such runs can agree on a wrong count, because they run at the same time.
    So `loop cells` adds the kind COMPACTED to each run: the pages that the
    kernel took for a compaction from the start to the end of the run.

    The smallest count of a cell stands when at least `runs` runs with no such
    page give it (unsettled()).  It also stands when it is equal to the row of
    the cell, because a compaction only adds faults, and the row came from a
    count that stood.  A count that does not stand has one of two
    causes.  The host compacted its memory beside too many runs, and then the
    count can be too high.  Or the runs with no compaction differ, and then
    the program or the allocator has a defect.

A kind
    A KIND is the group and the field of the line, such as memory.held-0s or
    work.take-instructions.  A hyphen takes the place of each underscore.  The
    program gives no kind of the group host.

`guard selftest tests.core.test_cells` does a test of the module.
"""

import hashlib
import json
import math
from collections.abc import Mapping
from dataclasses import dataclass, field
from pathlib import Path

from assay.core import cache

FORMAT = 1
RECORD_FILE = "alloc-cells.json"
# The groups of the line of a cell.
GROUPS = ("memory", "work")
# The kind of the page faults, and the kind of the pages that the kernel took for a compaction (the page faults).
FAULTS = "work.faults"
COMPACTED = "host.compacted-pages"
# The characters of the name of a cell, which is the ENTITY of a row of a ledger.
CELL_CHARACTERS = frozenset("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/._-")

type Kinds = Mapping[str, tuple[float, ...]]


class CellError(Exception):
    """A line of the program or a record that does not have its shape.  The message tells the position."""


@dataclass(frozen=True, slots=True)
class Cells:
    """The record of one build (the record): the values, the notes, the skipped cells and the failed cells."""

    program: str
    runs: int
    values: Mapping[str, Kinds]
    notes: Mapping[str, tuple[str, ...]] = field(default_factory=dict)
    skipped: Mapping[str, str] = field(default_factory=dict)
    failed: Mapping[str, str] = field(default_factory=dict)


def unsettled(cells: Cells, rows: Mapping[str, float]) -> dict[str, str]:
    """Return the text of the counts of each cell whose smallest count of page faults does not stand (the page faults).

    The cells are in the order of their names.  A run with no count of its compacted pages proves nothing.  Complexity:
    O(v log v) for the v values of the page faults.

    Args:
        cells: The record
        rows: The page faults of the row of each cell that has one
    """
    found: dict[str, str] = {}
    for name, kinds in sorted(cells.values.items()):
        counts = kinds.get(FAULTS, ())
        calm = [count for count, pages in zip(counts, kinds.get(COMPACTED, ()), strict=False) if pages == 0]
        if counts and min(counts) != rows.get(name) and calm.count(min(counts)) < cells.runs:
            shown = ", ".join(f"{count:,}" for count in sorted(counts))
            found[name] = (
                f"{calm.count(min(counts))} of its {len(calm)} runs with no compaction beside them give the smallest "
                f"count of {shown}"
            )
    return found


def is_cell_name(name: str) -> bool:
    """Tell if a text can be the name of a cell: at least one character, and each one in CELL_CHARACTERS."""
    return bool(name) and CELL_CHARACTERS.issuperset(name)


def number_of(where: str, kind: str, held: object) -> float:
    """Return a value of a line or of a record, which is a finite number of 0 or more.

    Raises:
        CellError: If the value is no such number
    """
    if isinstance(held, bool) or not isinstance(held, int | float) or not 0 <= held < math.inf:
        raise CellError(f"{where}: the value of {kind} is {held!r}, and a value is a finite number of 0 or more")
    return held


def object_of(where: str, name: str, held: object) -> dict[str, object]:
    """Return a part of a line or of a record that is an object.

    Raises:
        CellError: If the part is no object
    """
    if not isinstance(held, dict):
        raise CellError(f"{where}: the part {name} is no object")
    return held


def parse_line(text: str, name: str) -> dict[str, float]:
    """Read the line of JSON that the program gives for one cell, and return each value by its kind.

    Complexity: linear in the line.

    Args:
        text: The standard output of the program
        name: The cell that the caller asked for

    Raises:
        CellError: If the text is not one line of the program, or it names a different cell
    """
    where = f"the cell {name}"
    try:
        read = json.loads(text)
    except ValueError as problem:
        raise CellError(f"{where}: the output is not one line of JSON ({problem})") from None
    held = object_of(where, "line", read)
    if held.get("cell") != name:
        raise CellError(f"{where}: the output names the cell {held.get('cell')!r}")
    values: dict[str, float] = {}
    for group in GROUPS:
        for kind, value in object_of(where, group, held.get(group)).items():
            full = f"{group}.{kind.replace('_', '-')}"
            values[full] = number_of(where, full, value)
    if not values:
        raise CellError(f"{where}: the output holds no value")
    return values


def digest_of(program: Path) -> str:
    """Return the SHA-256 of the file of the program, in hexadecimal digits.

    Raises:
        OSError: If the file cannot be read
    """
    with open(program, "rb") as handle:
        return hashlib.file_digest(handle, "sha256").hexdigest()


def record_path(build: Path) -> Path:
    """Return the file of the record of a build."""
    return build / RECORD_FILE


def write_record(build: Path, cells: Cells) -> None:
    """Replace the record of a build in one step, so no reader sees a part of it.

    Raises:
        CellError: If two states hold one cell, or a name is no name of a cell
        OSError: If the file cannot be written
    """
    names = [*cells.values, *cells.skipped, *cells.failed]
    if len(set(names)) != len(names):
        raise CellError("a cell of the record is in two states")
    for name in names:
        if not is_cell_name(name):
            raise CellError(f"the name of the cell {name!r} holds a character other than a-z A-Z 0-9 / . _ -")
    held = {
        "format": FORMAT,
        "program": cells.program,
        "runs": cells.runs,
        "cells": {name: dict(kinds) for name, kinds in cells.values.items()},
        "notes": dict(cells.notes),
        "skipped": dict(cells.skipped),
        "failed": dict(cells.failed),
    }
    text = json.dumps(held, indent=1, sort_keys=True)
    cache.write_atomic(record_path(build), f"{text}\n".encode())


def kinds_of(where: str, held: object) -> Kinds:
    """Return the kinds of one cell of a record, each with one value for each run that gave it.

    Raises:
        CellError: If a kind holds no value, or a value is no finite number of 0 or more
    """
    kinds: dict[str, tuple[float, ...]] = {}
    for kind, values in object_of(where, "kinds", held).items():
        if not isinstance(values, list) or not values:
            raise CellError(f"{where}: the kind {kind} does not hold one value for each run that gave it")
        kinds[kind] = tuple(number_of(where, kind, value) for value in values)
    if not kinds:
        raise CellError(f"{where} holds no kind")
    return kinds


def texts_of(where: str, name: str, held: object) -> dict[str, str]:
    """Return a part of a record that gives a reason for each of its cells.

    Raises:
        CellError: If the part is no object of texts
    """
    found: dict[str, str] = {}
    for cell, reason in object_of(where, name, held).items():
        if not isinstance(reason, str):
            raise CellError(f"{where}: the part {name} holds no text for the cell {cell}")
        found[cell] = reason
    return found


def read_record(build: Path) -> Cells | None:
    """Read the record of a build, or return None when the build has none.

    Complexity: linear in the values.

    Raises:
        CellError: If the record cannot be read or does not have its shape
    """
    path = record_path(build)
    where = str(path)
    try:
        read = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        return None
    except (OSError, ValueError) as problem:
        raise CellError(f"{where}: the record cannot be read ({problem})") from None
    held = object_of(where, "record", read)
    if held.get("format") != FORMAT:
        raise CellError(f"{where}: the record does not have the format {FORMAT}")
    program, runs = held.get("program"), held.get("runs")
    if not isinstance(program, str) or isinstance(runs, bool) or not isinstance(runs, int) or runs < 1:
        raise CellError(f"{where}: the record holds no digest of its program or no count of its runs")
    values = {
        name: kinds_of(f"{where}: the cell {name}", kinds)
        for name, kinds in object_of(where, "cells", held.get("cells")).items()
    }
    notes: dict[str, tuple[str, ...]] = {}
    for name, lines in object_of(where, "notes", held.get("notes")).items():
        if not isinstance(lines, list) or not all(isinstance(line, str) for line in lines):
            raise CellError(f"{where}: the notes of the cell {name} are no list of texts")
        notes[name] = tuple(lines)
    return Cells(
        program,
        runs,
        values,
        notes,
        texts_of(where, "skipped", held.get("skipped")),
        texts_of(where, "failed", held.get("failed")),
    )
