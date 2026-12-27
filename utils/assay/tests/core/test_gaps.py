"""The test of the list of the known gaps (assay.core.gaps) and of the lines of `loop gaps` (assay.loop.gaps).

`guard selftest tests.core.test_gaps` runs the test.  The witness of the rule
known-gaps holds one plant for each kind of a finding.  This test holds the
form of a row, the changes that need words of the owner, and the lines of a
gap.  Exit 0 when each case holds, else 1.
"""

import tempfile
from pathlib import Path

from assay.core import gaps, testing
from assay.core import ledger as rule_ledger
from assay.core import rows as rows_grammar
from assay.loop import gaps as gap_list

COMMIT = "0123456789ab"
CELL = "phase-work/1KiB/256MiB/8t"
KIND = "memory.held-10s"
WORDS = "the owner, 2026-12-25: this case is not worth a cell"
SOURCE = "jemalloc, 5.3.0, preset options and 8 threads, 2026-12-25"


def row(
    name: str = "work-8t",
    place: str = f"cell={CELL} kind={KIND}",
    ours: str = "250.5",
    best: str = "42",
    state: str = "open",
    source: str = SOURCE,
    words: str = "",
    more: str = "",
) -> str:
    """Return the text of one row, whose preset is a gap of a cell."""
    head = f"gap {name} {place} unit=MiB ours={ours}@{COMMIT} best={best} state={state}{more}"
    return " | ".join([head, "8 threads free all and go on", source, *([words] if words else [])]) + "\n"


def gaps_of(*rows: str) -> dict[str, gaps.Gap]:
    """Return the gaps of a list with some rows."""
    return gaps.parse("format 1\n" + "".join(rows))


def refusal_of(text: str) -> str:
    """Return the message of the RowsError of a text, or an empty text when the text reads."""
    try:
        gaps.parse(text)
    except rows_grammar.RowsError as problem:
        return str(problem)
    return ""


def row_cases(expect: testing.Expect) -> None:
    """Check the fields of a row, and each wrong row (the file)."""
    found = gaps_of(row(), row("rate", "bench=bench_thread_scaling", "650", "700", more=" better=larger"))
    cell, rate = found["work-8t"], found["rate"]
    expect(
        "a row gives its place, its two real values, its commit and its texts",
        (cell.cell, cell.kind, cell.ours, cell.commit, cell.best, cell.source)
        == (CELL, KIND, 250.5, COMMIT, 42.0, SOURCE)
        and (rate.bench, rate.cell, rate.is_larger_better) == ("bench_thread_scaling", "", True),
    )
    unknown = gaps_of(row(best="unknown", source="-"))["work-8t"]
    expect("a best value that nobody measured is no level value", unknown.best is None and not unknown.is_level)
    level = {
        "a smaller value": (row(ours="41"), True),
        "an equal value": (row(ours="42"), True),
        "a larger value": (row(ours="43"), False),
        "a larger rate": (row(ours="43", more=" better=larger"), True),
        "a smaller rate": (row(ours="41", more=" better=larger"), False),
    }
    for name, (text, is_level) in level.items():
        expect(f"{name} is {'level' if is_level else 'a gap'}", gaps_of(text)["work-8t"].is_level == is_level)
    wrong = {
        "no format": (row(), "the first row is `format 1`"),
        "no text": ("", "the first row is `format 1`"),
        "two rows of one name": ("format 1\n" + row() + row(), "has a row in line 2 already"),
        "a name with a capital": ("format 1\n" + row("Work"), "NAME is lowercase words"),
        "no place": ("format 1\n" + row(place="kind=memory.peak"), "a gap has one place"),
        "two places": ("format 1\n" + row(place=f"cell={CELL} kind={KIND} bench=b"), "a gap has one place"),
        "a cell with no kind": ("format 1\n" + row(place=f"cell={CELL}"), "a gap has one place"),
        "a value with no commit": (("format 1\n" + row()).replace(f"@{COMMIT}", ""), "is not VALUE@COMMIT"),
        "a short commit": (("format 1\n" + row()).replace(COMMIT, "0123"), "is not VALUE@COMMIT"),
        "a value that is no number": ("format 1\n" + row(ours="much"), "the value of ours"),
        "a state that is no word of State": ("format 1\n" + row(state="done"), "is not one of open, cure"),
        "a field that no row has": ("format 1\n" + row(more=" hot=1"), "the key 'hot'"),
        "a direction other than larger": ("format 1\n" + row(more=" better=smaller"), "only the value larger"),
        "no unit": (("format 1\n" + row()).replace("unit=MiB ", ""), "has no field unit"),
        "a source with no version": ("format 1\n" + row(source="jemalloc, 2026-12-25"), "is not NAME, VERSION"),
        "a source with no date": ("format 1\n" + row(source="jemalloc, 5.3.0, preset, today"), "a date is YYYY-MM-DD"),
        "a known best value with no source": ("format 1\n" + row(source="-"), "is not NAME, VERSION"),
        "an unknown best value with a source": ("format 1\n" + row(best="unknown"), "has the source -"),
        "no case": (f"format 1\n{row().split(' | ')[0]}\n", "has the cells CASE | SOURCE"),
        "words of a different person": ("format 1\n" + row(words="the change needs it"), "the words of the owner"),
        "a dropped gap with no words": ("format 1\n" + row(state="dropped"), "only the owner drops a gap"),
    }
    for name, (text, message) in wrong.items():
        expect(f"a list with {name} is refused", message in refusal_of(text))


def change_cases(expect: testing.Expect) -> None:
    """Check which changes of a row need new words of the owner (the change of a row)."""
    base, level = row(), row(ours="42")
    bench = row(place="bench=bench_dialog", ours="42")
    free = {
        "an equal list": (base, base),
        "a new row": (base, base + row("second")),
        "a lower value of ours and a new state": (base, row(ours="100", state="cure")),
        "a higher value of ours": (base, row(ours="300")),
        "a best value that is harder to reach": (base, row(best="30")),
        "a best value that somebody measured": (row(best="unknown", source="-"), base),
        "a planned cell that has its row": (base.replace("cell=", "planned="), base),
        "a removal of a level row": (level, ""),
        "a removal of a dropped row": (row(state="dropped", words=WORDS), ""),
    }
    for name, (before, after) in free.items():
        expect(f"{name} needs no words", not gaps.weakened(gaps_of(before), gaps_of(after)))
    weaker = {
        "a removal of a row that is not level": (base, "", "its real value is not level"),
        "a removal of a row with a bench": (bench, "", "its value comes from a bench"),
        "a best value that is easier to reach": (base, row(best="60"), "its best value is easier"),
        "a best value that goes away": (base, row(best="unknown", source="-"), "its best value is easier"),
        "a rate that is easier to reach": (
            row(more=" better=larger"),
            row(best="41", more=" better=larger"),
            "its best value is easier",
        ),
        "another cell": (base, base.replace("/8t", "/1t"), "it has another cell"),
        "another kind": (base, base.replace("-10s", "-1s"), "it has another cell"),
        "another unit": (base, base.replace("unit=MiB", "unit=GiB"), "another unit"),
        "another direction": (base, row(more=" better=larger"), "another unit or direction"),
        "a dropped gap": (base, row(state="dropped", words=WORDS), "only the owner drops a gap"),
    }
    for name, (before, after, reason) in weaker.items():
        found = gaps.weakened(gaps_of(before), gaps_of(after))
        expect(
            f"{name} needs words of the owner",
            len(found) == 1 and found[0][0] == "work-8t" and reason in found[0][1],
        )
    old, new = (row(best=best, words=WORDS) for best in ("42", "60"))
    expect(
        "the words of the row are the words of the change",
        gaps.weakened(gaps_of(base), gaps_of(new))[0][2] == WORDS,
    )
    expect("words that the row held before allow nothing", gaps.weakened(gaps_of(old), gaps_of(new))[0][2] == "")


def line_cases(expect: testing.Expect) -> None:
    """Check the three numbers of the lines, and which gaps the gate shows (assay.loop.gaps)."""
    rate = row("rate", "bench=bench_dialog", "650", "700", more=" better=larger")
    with tempfile.TemporaryDirectory(prefix="test-gaps-") as scratch:
        root = Path(scratch)
        expect(
            "a tree with no list has no gap", gaps.read(root) == {} and gap_list.moved_lines(root, {(KIND, CELL)}) == []
        )
        (root / gaps.GAPS_FILE).parent.mkdir(parents=True)
        (root / gaps.GAPS_FILE).write_text("format 1\n" + row() + rate, encoding="utf-8")
        found = gaps.read(root)
        expect(
            "a cell with no row has no lock yet",
            gap_list.gap_lines(found["work-8t"], gap_list.read_locks(root))[1]
            == f"  lock: none yet, because the cell {CELL} has no row of {KIND}",
        )
        ledger = rule_ledger.ledger_path("alloc-memory", root)
        ledger.parent.mkdir(parents=True)
        reason = "the measure of the landing gate"
        ledger.write_text(
            f"format 1\nrule alloc-memory\n- | {KIND} | 262594560 | {CELL} | {reason}\n", encoding="utf-8"
        )
        shown = [
            "work-8t (open): 8 threads free all and go on",
            f"  lock: 262,594,560 bytes, {KIND} of {CELL}",
            f"  ours: 250.5 MiB, at {COMMIT}",
            f"  best: 42 MiB, {SOURCE}",
        ]
        expect(
            "a gap gives the lock, our value and the best one by these names",
            gap_list.gap_lines(found["work-8t"], gap_list.read_locks(root)) == shown,
        )
        expect(
            "a value of a bench has no lock",
            gap_list.gap_lines(found["rate"], {})[1]
            == "  lock: none, because the value of the bench bench_dialog has no exact count",
        )
        expect("a moved row gives the lines of its gap alone", gap_list.moved_lines(root, {(KIND, CELL)}) == shown)
        expect("a row of no gap gives no line", gap_list.moved_lines(root, {("memory.peak", CELL)}) == [])
        (root / gaps.GAPS_FILE).write_text("damaged\n", encoding="utf-8")
        expect("a list that does not read gives no line", gap_list.moved_lines(root, {(KIND, CELL)}) == [])


def main(argv: list[str]) -> int:
    """Run the cases (assay.core.testing)."""
    return testing.run("tests.core.test_gaps", argv, [row_cases, change_cases, line_cases])
