"""loop gaps — print the list of the known gaps, with the three numbers of each one.

Usage
    loop gaps

    The command reads utils/known-gaps.txt (assay.core.gaps) and the ledgers of
    the cells, and it measures nothing.  Each gap has its state, its case and
    three numbers, and these names always mean the same:
      lock   the row of the cell in its ledger, which no change makes worse
      ours   the measured value of this program with the real clock
      best   the measured value of the best other program
    The lock can have a planted clock, so the lines never compare it with the
    two others.

    The gate prints the same lines for each gap whose cell a landing moved
    (moved_lines()).

Exit codes
    0  the list is printed, also an empty one
    1  the list does not read
    2  the arguments are wrong

`guard selftest tests.core.test_gaps` does a test of the module.
"""

from collections.abc import Collection, Mapping
from pathlib import Path

from assay.core import cells as cell_record
from assay.core import cli, gaps, paths
from assay.core import report as check_report
from assay.core import rows as rows_grammar
from assay.core.exit import ExitCode
from assay.loop import cells

type Locks = Mapping[str, Mapping[str, float]]


def read_locks(root: Path) -> dict[str, dict[str, float]]:
    """Return the value of each row of the ledgers of the cells of a tree, by its kind and its cell."""
    return {kind: rows for suite in cell_record.SUITES for kind, rows in cells.read_rows(root, suite).items()}


def number_text(value: float) -> str:
    """Return a number with a comma between each three digits, and with no fraction when it has none."""
    return f"{int(value) if float(value).is_integer() else value:,}"


def lock_text(gap: gaps.Gap, locks: Locks) -> str:
    """Return the lock of a gap: the row of its cell, or the reason why it has none."""
    if gap.bench:
        return f"none, because the value of the bench {gap.bench} has no exact count"
    value = locks.get(gap.kind, {}).get(gap.cell)
    if value is None:
        return f"none yet, because the cell {gap.cell} has no row of {gap.kind}"
    return f"{number_text(value)} {cell_record.COSTS[gap.kind].unit}, {gap.kind} of {gap.cell}"


def gap_lines(gap: gaps.Gap, locks: Locks) -> list[str]:
    """Return the lines of one gap: its name, its state and its case, and then each of the three numbers."""
    best = "unknown" if gap.best is None else f"{number_text(gap.best)} {gap.unit}, {gap.source}"
    return [
        f"{gap.name} ({gap.state}): {gap.case}",
        f"  lock: {lock_text(gap, locks)}",
        f"  ours: {number_text(gap.ours)} {gap.unit}, at {gap.commit}",
        f"  best: {best}",
        *([f"  words: {gap.words}"] if gap.words else []),
    ]


def moved_lines(root: Path, moved: Collection[tuple[str, str]]) -> list[str]:
    """Return the lines of each gap whose cell is one of some moved rows, each a kind and a cell.

    A list that does not read gives no line, because the rule known-gaps refuses it.  Complexity: linear in the gaps and
    in the rows of the ledgers.
    """
    try:
        named = [gap for gap in gaps.read(root).values() if (gap.kind, gap.cell) in moved]
    except rows_grammar.RowsError, OSError:
        return []
    locks = read_locks(root) if named else {}
    return [line for gap in named for line in gap_lines(gap, locks)]


def main(argv: list[str]) -> int:
    """Print the list of the known gaps (the docstring of the module gives the exit codes)."""
    cli.parser("loop gaps", "print the list of the known gaps, with the lock, our value and the best one").parse_args(
        argv
    )
    try:
        found = gaps.read(paths.REPO_ROOT)
    except (rows_grammar.RowsError, OSError) as problem:
        check_report.write_line(f"loop gaps: {problem}", is_error=True)
        return ExitCode.FINDINGS
    locks = read_locks(paths.REPO_ROOT)
    for gap in found.values():
        for line in gap_lines(gap, locks):
            check_report.write_line(line)
    count = sum(1 for gap in found.values() if gap.state is not gaps.State.DROPPED)
    check_report.write_line(f"loop gaps: {count} known gaps")
    return ExitCode.OK
