"""cells — the record of the measured cells of a program in one build.

A program of cells measures one cell in each call, and it gives one line of
JSON.  `loop cells BUILD_DIR` (assay.loop.cells) runs each cell some times,
and it writes one file for the program, such as BUILD_DIR/alloc-cells.json.

Suites
    A Suite names one program of cells, with its record, the cache of its kept
    records, and the rules that judge it:
      alloc  bench_alloc_cells, the cells of the allocator
      door   bench_door_cells, the cells of the parallel loops and of the
             channels
    So a change of a loop measures no cell of the allocator again.  The gate,
    `loop cells` and the rules treat each suite alike.  A build with no program
    of a suite has no record of it.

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
    runs, and they give the reason.  A cell with one kind can leave its only
    kind out.  Such a run counts as a run when it gives a reason, and the cell
    stays measured.  A run with no value and no reason is a failure.

The narrow losses
    The instructions of one program are not the same in each run.  A take of
    1 GiB gives 985 to 990 on a crowded host, and the work beside it changes
    the count.  The value of a cell is its smallest count, so all its runs can
    be high by chance, and an equal program then looks like a loss.  So
    `loop cells` runs a cell some times more when its value passes the limit
    of its row by no more than the noise (narrow_losses()).  More runs hide
    no loss: a program that needs more instructions has no small count.

The page faults
    The kernel moves pages of a process when it compacts the memory of the
    host.  A touch of a page on its way gives one page fault more, so a run
    beside a compaction can count some faults that are not its own.  Three
    such runs can agree on a wrong count, because they run at the same time.
    So `loop cells` adds the kind COMPACTED to each run: the pages that the
    kernel took for a compaction from the start to the end of the run.

    The smallest count of a cell stands when at least `runs` runs with no such
    page give it (unsettled()).  It also stands when it is in the noise of the
    row of the cell, because such a count is no finding and changes no row.  The
    way in which the kernel holds the file of the program can move each count of
    a round by one.  A count that does not stand has one of two
    causes.  The host compacted its memory beside too many runs, and then the
    count can be too high.  Or the runs with no compaction differ, and then
    the program or the allocator has a defect.

Many small losses
    One instruction more in one cell is in the noise of its row.  The same
    instruction in many cells is a real loss, because the short path of a take
    serves most cells.  So the values of a kind that are one or more above their
    rows are together a loss from Cost.many cells on (small_losses()).  In each
    ordered pair of 60 rounds of one program on 2026-12-24, noise put at most 8
    cells of the take, 5 of the give and 3 of the round there.  One instruction
    more in the shortest take puts 43 cells there.

An exact loss
    Each run of one program gives the same value of an exact kind.  So a
    larger value is a real loss, also when only some runs give it.  A later
    record of the same program in a build keeps it (with_earlier_losses()).

The kept record
    A record with all its runs can serve a later program.  A cell of the later
    program keeps them when its one run agrees with them, and when neither is a
    loss against the rows (agreeing_cells()).  A comparison with the kept value
    alone would let a loss of two times the noise pass: one between the row and
    the kept value, and one between the kept value and the run.  A cell with a
    kind that has no row gets all its runs.  The values always come from all the
    runs of some program, so many small steps in the noise never add up with no
    full measure.

    One limit is known.  An exact loss that shows only in some runs has one
    chance to show in a cell that agrees, and three in each other cell.

A kind
    A KIND is the group and the field of the line, such as memory.held-0s or
    work.take-instructions.  A hyphen takes the place of each underscore.  The
    program gives no kind of the group host.

`guard selftest tests.core.test_cells` does a test of the module.
"""

import hashlib
import json
import math
from collections.abc import Collection, Mapping
from dataclasses import dataclass, field, replace
from pathlib import Path

from assay.core import cache

FORMAT = 1


@dataclass(frozen=True, slots=True)
class Suite:
    """One program of cells (the suites): its name, its file in a build, the file of its record in the build, the cache
    of its kept records, the groups of the line of a cell, and the rules that judge its record."""

    name: str
    program: Path
    record: str
    store: str
    groups: tuple[str, ...]
    rules: tuple[str, ...]


ALLOC = Suite(
    "alloc",
    Path("bench") / "bench_alloc_cells",
    "alloc-cells.json",
    "alloc-cells",
    ("memory", "work"),
    ("alloc-memory", "alloc-work"),
)
DOOR = Suite(
    "door", Path("bench") / "bench_door_cells", "door-cells.json", "door-cells", ("work", "code"), ("door-work",)
)
SUITES = (ALLOC, DOOR)
# The fields of the line of a cell that are no group: its name, its family and the condition of its host.
HEAD_FIELDS = frozenset({"cell", "family", "host"})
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


@dataclass(frozen=True, slots=True)
class Cost:
    """What a kind counts, and its noise: a share of the value and a fixed amount.  An exact kind has no noise.

    `many` is the count of the cells that are together a loss when each of them is one or more above its row (many small
    losses).  With 1, each such cell is a loss alone.  0 is for a kind with no such count.
    """

    unit: str
    share: float = 0.0
    amount: float = 0.0
    many: int = 0

    @property
    def is_exact(self) -> bool:
        """Tell if each run of one program gives the same value."""
        return not (self.share or self.amount)

    def value_of(self, runs: tuple[float, ...]) -> float:
        """Return the value of the runs: the smallest for a kind with noise, and the largest for an exact kind."""
        return max(runs) if self.is_exact else min(runs)

    def limit_of(self, row: float) -> float:
        """Return the largest value that a row lets pass."""
        return row * (1.0 + self.share) + self.amount

    def agrees(self, one: float, other: float) -> bool:
        """Tell if each of two values is in the noise of the other one."""
        return one <= self.limit_of(other) and other <= self.limit_of(one)

    def is_at_row(self, value: float, row: float) -> bool:
        """Tell if a value is no loss against its row, also not a part of many small losses."""
        return value <= self.limit_of(row) and (not self.many or value < row + 1)

    def is_confirmed(self, runs: tuple[float, ...]) -> bool:
        """Tell if a second run agrees with the value of the runs, so one odd run gives no row."""
        least = sorted(runs)[:2]
        return self.is_exact or (len(least) == 2 and self.agrees(least[0], least[1]))


# The noise of the counter of the processor: two runs of one program differ by less, also on a crowded host.
INSTRUCTIONS = Cost("instructions", share=0.002, amount=1, many=20)
# The same share with no whole instruction, for a cell that divides by so many calls that the counter adds less than one.
# A pop of a channel has about 9 instructions, so one more in each pop is a loss.  With many=1, one whole instruction is
# a loss at each size of the row, also where the share is larger than one.
CALLS = Cost("instructions", share=0.002, many=1)
# The cost of each kind that a rule judges.  A kind of the record with no cost is a fact.
COSTS: Mapping[str, Cost] = {
    "memory.peak": Cost("bytes"),
    "memory.mapped-peak": Cost("bytes"),
    "memory.held-0s": Cost("bytes"),
    "memory.held-1s": Cost("bytes"),
    "memory.held-5s": Cost("bytes"),
    "memory.held-10s": Cost("bytes"),
    "memory.step-bytes": Cost("bytes"),
    "work.mappings": Cost("mappings"),
    FAULTS: Cost("page faults", amount=4),
    "work.system-calls": Cost("system calls"),
    "work.take-instructions": INSTRUCTIONS,
    "work.give-instructions": INSTRUCTIONS,
    "work.round-instructions": INSTRUCTIONS,
    "work.step-calls": Cost("system calls"),
    "work.claimed-chunks": Cost("chunks"),
    "work.shard-instructions": CALLS,
    "work.call-instructions": CALLS,
    "code.instructions": Cost("instructions"),
}


def values_by_kind(cells: Cells) -> dict[str, dict[str, float]]:
    """Return the value of each cell by its kind, for the kinds of COSTS.  Complexity: linear in the values."""
    found: dict[str, dict[str, float]] = {}
    for name, kinds in cells.values.items():
        for kind in COSTS.keys() & kinds.keys():
            found.setdefault(kind, {})[name] = COSTS[kind].value_of(kinds[kind])
    return found


def small_losses(kind: str, values: Mapping[str, float], rows: Mapping[str, float]) -> frozenset[str]:
    """Return the cells whose value is one or more above their row, when Cost.many of them are (many small losses)."""
    above = frozenset(name for name, value in values.items() if name in rows and value >= rows[name] + 1)
    return above if 0 < COSTS[kind].many <= len(above) else frozenset()


def agreeing_cells(cells: Cells, kept: Cells, rows: Mapping[str, Mapping[str, float]]) -> frozenset[str]:
    """Return the cells of a record whose values agree with a kept record and are no loss against their rows (the kept
    record).

    Such a cell gives the same kinds as the kept record.  Each value is in the noise of the kept one, and neither of the
    two is a loss against the row of the cell (Cost.is_at_row()).  Complexity: linear in the values.

    Args:
        cells: The record of one run of each cell
        kept: The kept record
        rows: The row of each cell by its kind
    """
    before = values_by_kind(kept)
    agreed = {
        name for name in cells.values if name in kept.values and cells.values[name].keys() == kept.values[name].keys()
    }
    for kind, values in values_by_kind(cells).items():
        cost, limits = COSTS[kind], rows.get(kind, {})
        agreed -= {
            name
            for name in agreed & values.keys()
            if name not in limits
            or not cost.agrees(values[name], before[kind][name])
            or not cost.is_at_row(max(values[name], before[kind][name]), limits[name])
        }
    return frozenset(agreed)


def with_kept(cells: Cells, kept: Cells, names: Collection[str]) -> Cells:
    """Return a record whose named cells have the values of a kept record, which come from all their runs."""
    values = {name: kept.values[name] if name in names else kinds for name, kinds in cells.values.items()}
    return replace(cells, values=values)


def narrow_losses(cells: Cells, rows: Mapping[str, Mapping[str, float]]) -> frozenset[str]:
    """Return the cells whose instructions pass the limit of a row by no more than the noise (the narrow losses).

    Complexity: linear in the values.

    Args:
        cells: The record of the runs of each cell
        rows: The row of each cell by its kind
    """
    found = set()
    for kind, values in values_by_kind(cells).items():
        cost, limits = COSTS[kind], rows.get(kind, {})
        if cost.unit != INSTRUCTIONS.unit or cost.is_exact:
            continue
        for name in values.keys() & limits.keys():
            limit = cost.limit_of(limits[name])
            if limit < values[name] <= cost.limit_of(limit):
                found.add(name)
    return frozenset(found)


def without(cells: Cells, names: Collection[str]) -> Cells:
    """Return a record with no value and no note of the named cells."""
    values = {name: kinds for name, kinds in cells.values.items() if name not in names}
    return replace(cells, values=values, notes={name: notes for name, notes in cells.notes.items() if name in values})


def with_earlier_losses(cells: Cells, earlier: Cells) -> Cells:
    """Return a record that also holds each larger value of an exact kind of an earlier record of the same program.

    A larger exact value is real, also when only some runs give it.  So a second call of `loop cells` in one round
    cannot lose it (an exact loss).  Complexity: linear in the values.
    """
    values: dict[str, Kinds] = {}
    for name, kinds in cells.values.items():
        joined = dict(kinds)
        for kind, runs in earlier.values.get(name, {}).items():
            cost = COSTS.get(kind)
            if cost is not None and cost.is_exact and kind in joined and max(runs) > max(joined[kind]):
                joined[kind] = (*joined[kind], max(runs))
        values[name] = joined
    return replace(cells, values=values)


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
        is_at_row = bool(counts) and name in rows and COSTS[FAULTS].agrees(min(counts), rows[name])
        if counts and not is_at_row and calm.count(min(counts)) < cells.runs:
            shown = ", ".join(f"{count:,}" for count in sorted(counts))
            found[name] = (
                f"{calm.count(min(counts))} of its {len(calm)} runs with no compaction beside them give the smallest "
                f"count of {shown}"
            )
    return found


def is_empty(kinds: Kinds) -> bool:
    """Tell if no run of a measured cell gave a value, so the cell holds only the fact of the host (an absent kind)."""
    return kinds.keys() <= {COMPACTED}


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


def parse_line(text: str, name: str, suite: Suite) -> dict[str, float]:
    """Read the line of JSON that the program gives for one cell, and return each value by its kind.

    A line can hold no value, because a run can leave each kind of its cell out (an absent kind).  Complexity: linear in
    the line.

    Args:
        text: The standard output of the program
        name: The cell that the caller asked for
        suite: The suite of the program, whose groups the line holds

    Raises:
        CellError: If the text is not one line of the program, it names a different cell, or it holds a group that the
            suite does not have
    """
    where = f"the cell {name}"
    try:
        read = json.loads(text)
    except ValueError as problem:
        raise CellError(f"{where}: the output is not one line of JSON ({problem})") from None
    held = object_of(where, "line", read)
    if held.get("cell") != name:
        raise CellError(f"{where}: the output names the cell {held.get('cell')!r}")
    other = sorted(held.keys() - HEAD_FIELDS - set(suite.groups))
    if other:
        raise CellError(f"{where}: the output holds the part {other[0]}, and the suite {suite.name} has no such group")
    values: dict[str, float] = {}
    for group in suite.groups:
        for kind, value in object_of(where, group, held.get(group)).items():
            full = f"{group}.{kind.replace('_', '-')}"
            values[full] = number_of(where, full, value)
    return values


def digest_of(program: Path) -> str:
    """Return the SHA-256 of the file of the program, in hexadecimal digits.

    Raises:
        OSError: If the file cannot be read
    """
    with open(program, "rb") as handle:
        return hashlib.file_digest(handle, "sha256").hexdigest()


def record_path(build: Path, suite: Suite) -> Path:
    """Return the file of the record of a suite in a build."""
    return build / suite.record


def write_record(build: Path, cells: Cells, suite: Suite) -> None:
    """Replace the record of a suite in a build in one step, so no reader sees a part of it.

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
    cache.write_atomic(record_path(build, suite), f"{text}\n".encode())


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


def read_record(build: Path, suite: Suite) -> Cells | None:
    """Read the record of a suite in a build, or return None when the build has none.

    Complexity: linear in the values.

    Raises:
        CellError: If the record cannot be read or does not have its shape
    """
    path = record_path(build, suite)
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
