"""known-gaps — each row of the list of the known gaps names something that measures it.

The list is utils/known-gaps.txt, and assay.core.gaps gives its form.  The
rule reads the list, the ledgers of the cells and the files of bench/.

Kinds
    row    the list does not read, or a row does not have its form.  Examples
           are a best value with no version or date, and a dropped gap with no
           words of the owner
    kind   no rule of the cells judges the kind of a row, so it never gets a
           lock
    cell   a row with cell=CELL, and no ledger has a row of that cell and kind.
           A new cell is planned=CELL until the gate has written its row
    bench  a row with bench=TARGET, and the tree has no file bench/TARGET.cpp

The rule compares no list with an earlier one.  `loop land` compares the list
of a request with the one of its base, and it refuses a weaker one
(assay.loop.land, the rows of the owner).

Complexity: linear in the rows of the list and of the ledgers.
"""

from assay.core import cells as cell_record
from assay.core import gaps
from assay.core import report as check_report
from assay.core import rows as rows_grammar
from assay.guard.engines.meta.runner import MetaContext
from assay.loop import gaps as gap_list

RULE = "known-gaps"


def place_problem(context: MetaContext, gap: gaps.Gap, locks: gap_list.Locks) -> tuple[str, str]:
    """Return the kind and the text of the problem of the place of a gap, or two empty texts (the kinds)."""
    if gap.bench:
        if (context.root / "bench" / f"{gap.bench}.cpp").is_file():
            return "", ""
        return "bench", f"the tree has no bench bench/{gap.bench}.cpp"
    if gap.kind not in cell_record.COSTS:
        return "kind", f"no rule of the cells judges the kind {gap.kind}"
    if gap.is_planned or gap.cell in locks.get(gap.kind, {}):
        return "", ""
    return "cell", (
        f"no ledger has a row of {gap.kind} for the cell {gap.cell}.  Write planned={gap.cell} until the gate has "
        f"written the row"
    )


def findings(context: MetaContext) -> list[check_report.Finding]:
    """Give each row of the list with a wrong form or a wrong place."""
    try:
        found = gaps.read(context.root)
    except rows_grammar.RowsError as problem:
        message = str(problem).split(": ", 1)[-1]
        return [check_report.Finding("error", gaps.GAPS_FILE, problem.line, RULE, message, "row")]
    locks = gap_list.read_locks(context.root)
    placed = [(gap, *place_problem(context, gap, locks)) for gap in found.values()]
    return [
        check_report.Finding("error", gaps.GAPS_FILE, gap.row.line, RULE, f"{gap.name}: {text}", kind, gap.name)
        for gap, kind, text in placed
        if kind
    ]
