"""gaps — the list of the known gaps: each case where another program is better than this one.

Three numbers
    A gap has three numbers, and `loop gaps` prints them with these names:
      lock   the row of the cell in a ledger of the cells.  The gate refuses a
             change that makes it worse.  A cell of threads in turns has a
             planted clock, so its lock is never compared with the two others
      ours   the measured value of this program with the real clock, and the
             commit that gave it
      best   the measured value of the best other program, with its name, its
             version, its conditions and its date
    A gap closes only when `ours` is level with `best` or better.  The lock
    alone closes nothing, because it has no value of another program.

File
    GAPS_FILE obeys the rows grammar (assay.core.rows).  After the row
    `format 1`, each row is one gap in one line:
        gap NAME PLACE unit=UNIT ours=VALUE@COMMIT best=VALUE state=STATE | CASE | SOURCE
    PLACE names what measures the gap:
      cell=CELL kind=KIND     a cell with a row of that kind in a ledger
      planned=CELL kind=KIND  a cell whose row the gate has not written yet.  The
                              lock shows as soon as the row stands
      bench=TARGET            a bench of the directory bench, for a value with no
                              exact count, such as a rate between two cores.
                              `loop nightly` runs each bench
    UNIT is one word, such as MiB or M-items/s.  A smaller value is better,
    or a larger one with the field better=larger.  `best=unknown` tells that
    no other program is measured yet, and SOURCE is then "-".
    STATE is a word of State:
      open     nobody has a cure
      cure     a cure is written, and it is not on main
      owner    a cure waits for a decision of the owner
      dropped  the owner gives the gap up, with their words
    CASE tells the work in words.  SOURCE is NAME, VERSION, CONDITIONS, DATE
    of the best program, with a comma between the parts.  CONDITIONS can hold
    more commas.
    A third cell holds the words of the owner, in the form of a raised row of
    a ledger: `the owner, YYYY-MM-DD: WORDS`.

Change of a row
    weakened() compares two texts of the list, and `loop land` refuses a
    change with a line of it.  Without new words of the owner, a change
      * removes a row only when `ours` is level with `best` or better, and
        never a row with a bench
      * never makes `best` easier to reach
      * never gives a row another place, unit or direction
      * never drops a gap
    A planned cell becomes a cell with no words.  A dropped row can go at any
    time, because its words stand in the history.

`guard selftest tests.core.test_gaps` does a test of the module.
"""

import enum
import re
from collections.abc import Mapping
from dataclasses import dataclass
from pathlib import Path

from assay.core import rows as rows_grammar

GAPS_FILE = "utils/known-gaps.txt"
UNKNOWN = "unknown"
FIELDS = frozenset({"cell", "planned", "kind", "bench", "unit", "ours", "best", "better", "state"})
COMMIT = re.compile(r"[0-9a-f]{9,40}")
DATE = re.compile(r"[0-9]{4}-[0-9]{2}-[0-9]{2}")
OWNER_WORDS = re.compile(r"the owner, [0-9]{4}-[0-9]{2}-[0-9]{2}: \S.*")


class State(enum.StrEnum):
    """The state of a gap (the file)."""

    OPEN = "open"
    CURE = "cure"
    OWNER = "owner"
    DROPPED = "dropped"


@dataclass(frozen=True, slots=True)
class Gap:
    """One row of the list (the file).  `best` is None for a best value that nobody measured."""

    row: rows_grammar.Row
    name: str
    unit: str
    ours: float
    commit: str
    best: float | None
    state: State
    case: str
    source: str
    words: str = ""
    cell: str = ""
    kind: str = ""
    bench: str = ""
    is_planned: bool = False
    is_larger_better: bool = False

    @property
    def is_level(self) -> bool:
        """Tell if the real value of this program is level with the best one or better."""
        return self.best is not None and not self.is_worse(self.ours, self.best)

    def is_worse(self, one: float, other: float) -> bool:
        """Tell if one value of the gap is worse than another."""
        return one < other if self.is_larger_better else one > other


def source_problem(source: str) -> str:
    """Return the problem of the source of a best value, or an empty text."""
    parts = [part.strip() for part in source.split(",")]
    if len(parts) < 4 or not all(parts):
        return f"the source {source!r} is not NAME, VERSION, CONDITIONS, DATE"
    if DATE.fullmatch(parts[-1]) is None:
        return f"the source ends with {parts[-1]!r}, and a date is YYYY-MM-DD"
    return ""


def gap_of(row: rows_grammar.Row) -> Gap:
    """Read one row of the list.

    Raises:
        RowsError: If the row does not have its form (the file)
    """
    if len(row.words) < 3 or row.words[0] != "gap" or not rows_grammar.is_kind(row.words[1]):
        raise row.error("a row is `gap NAME FIELD... | CASE | SOURCE`, and NAME is lowercase words with a hyphen")
    held = rows_grammar.fields(row, FIELDS)
    missing = sorted({"unit", "ours", "best", "state"} - held.keys())
    if missing:
        raise row.error(f"the gap has no field {missing[0]}")
    places = [key for key in ("cell", "planned", "bench") if key in held]
    if len(places) != 1 or ("kind" in held) == ("bench" in held):
        raise row.error("a gap has one place: cell=CELL kind=KIND, planned=CELL kind=KIND, or bench=TARGET")
    if held.get("better", "larger") != "larger":
        raise row.error("the field better has only the value larger.  A smaller value is better with no field")
    if held["state"] not in tuple(State):
        raise row.error(f"the state {held['state']!r} is not one of {', '.join(State)}")
    value, at, commit = held["ours"].partition("@")
    if not at or COMMIT.fullmatch(commit) is None:
        raise row.error(f"ours={held['ours']} is not VALUE@COMMIT, with at least 9 digits of the commit")
    if len(row.cells) not in (2, 3) or not row.cells[0]:
        raise row.error("a gap has the cells CASE | SOURCE, and a third one only for the words of the owner")
    case, source, words = (*row.cells, "")[:3]
    is_unknown = held["best"] == UNKNOWN
    problem = (
        ("a best value that is unknown has the source -" if source else "") if is_unknown else source_problem(source)
    )
    if problem:
        raise row.error(problem)
    if len(row.cells) == 3 and (OWNER_WORDS.fullmatch(words) is None or not words.isprintable()):
        raise row.error("the third cell holds the words of the owner: `the owner, YYYY-MM-DD: WORDS`")
    if held["state"] == State.DROPPED and not words:
        raise row.error("only the owner drops a gap, and the third cell then holds their words")
    return Gap(
        row,
        row.words[1],
        held["unit"],
        rows_grammar.decimal(value, row, "value of ours"),
        commit,
        None if is_unknown else rows_grammar.decimal(held["best"], row, "value of best"),
        State(held["state"]),
        case,
        source,
        words,
        held.get("cell", held.get("planned", "")),
        held.get("kind", ""),
        held.get("bench", ""),
        "planned" in held,
        "better" in held,
    )


def parse(text: str, shown: str = GAPS_FILE) -> dict[str, Gap]:
    """Return each gap of the text of the list by its name, in the order of the file.  Complexity: linear in the text.

    Raises:
        RowsError: If the text does not obey the grammar, a row does not have its form, or two gaps have one name
    """
    rows = rows_grammar.parse(text, shown)
    if not rows or rows[0].words != ("format", "1") or rows[0].cells:
        raise rows_grammar.RowsError(shown, rows[0].line if rows else 1, "the first row is `format 1`")
    found: dict[str, Gap] = {}
    for row in rows[1:]:
        gap = gap_of(row)
        if gap.name in found:
            raise row.error(f"the gap {gap.name} has a row in line {found[gap.name].row.line} already")
        found[gap.name] = gap
    return found


def read(root: Path) -> dict[str, Gap]:
    """Return the gaps of a tree, or none when the tree has no list.

    Raises:
        RowsError: If the list does not read
        OSError: If the file cannot be read
    """
    path = root / GAPS_FILE
    return parse(rows_grammar.decode(path.read_bytes(), GAPS_FILE)) if path.is_file() else {}


def is_easier(before: Gap, after: Gap) -> bool:
    """Tell if the best value of a gap is easier to reach than before, with one direction and one unit."""
    if before.best is None:
        return False
    return after.best is None or before.is_worse(after.best, before.best)


def change_problem(before: Gap, after: Gap | None) -> str:
    """Return the reason why a change of a gap needs new words of the owner, or an empty text."""
    if before.state is State.DROPPED:
        return ""
    if after is None:
        if before.bench:
            return "its value comes from a bench, and only the owner removes such a row"
        return "" if before.is_level else "its real value is not level with the best one"
    if (before.cell, before.kind, before.bench) != (after.cell, after.kind, after.bench):
        return "it has another cell, kind or bench"
    if (before.unit, before.is_larger_better) != (after.unit, after.is_larger_better):
        return "it has another unit or direction"
    if is_easier(before, after):
        return "its best value is easier to reach"
    return "only the owner drops a gap" if after.state is State.DROPPED else ""


def weakened(before: Mapping[str, Gap], after: Mapping[str, Gap]) -> list[tuple[str, str, str]]:
    """Return each change that needs words of the owner: its gap, its reason, and the new words that it brings.

    The words are empty when the row brings none, and also when it held them before.  Complexity: linear in the gaps.
    """
    found: list[tuple[str, str, str]] = []
    for name, held in before.items():
        problem = change_problem(held, after.get(name))
        if problem:
            words = after[name].words if name in after else ""
            found.append((name, problem, words if words != held.words else ""))
    return found
