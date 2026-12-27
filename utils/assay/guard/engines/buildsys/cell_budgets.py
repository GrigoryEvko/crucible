"""cell budgets — no measured value of a cell goes above its row.

Rules
    `loop cells BUILD_DIR --suite NAME` runs the program of a suite of a
    build, and it writes the record of its cells (assay.core.cells, the
    suites).  Three rules judge the records, and KINDS gives the kinds of each
    one:
      alloc-memory  the peak of the memory, the peak of the address space, the
                    memory that a cell keeps after its work, also 1, 5 and
                    10 s later on a planted clock, the bytes of one purge step,
                    and the mappings
      alloc-work    the page faults, the system calls, the user instructions of
                    a take, of a give and of a round, the calls of one purge
                    step, and the chunks that threads claim beside it
      door-work     the user instructions of one shard of a parallel loop and
                    of one call of a channel, and the instructions in the code
                    of a large caller

Configuration
    A value changes with the flags of the build, so the rules judge only a
    build of CONFIGURATION.  They do not apply to a build of a different one.
    They also do not apply to a build with no program, when that build has no
    record and the ledger has no row.

Rows
    utils/ledgers/RULE.txt holds one row for each kind of each cell:
        - | KIND | VALUE | CELL | REASON
    KIND is a kind of the record, such as memory.peak.  A value of 0 has a row
    too, so a cell with no page fault cannot start to make some in silence.
    The REASON is MEASURED_REASON for a row that the gate wrote, or the words
    of the owner in the form OWNER_REASON.

    A removed row stays in the ledger with its last value and with the reason
    'removed by the owner, YYYY-MM-DD: WORDS'.  So the ledger holds the words
    of each removal, and a row that is not there any more is always a hand
    edit.  A removed row lets its cell or its kind be absent.  When the value
    comes back, the row judges it again, and the next write gives the row the
    reason of the gate.

A value
    Most kinds are exact: each run of one program gives the same number.  The
    value of such a kind is the largest of the runs, so one run above the row
    is a finding.  The host adds some page faults and some instructions to a
    run, and it takes none away.  The value of such a kind is the smallest of
    the runs, and KINDS gives the noise that it can have above its row.

    The smallest count of page faults of a cell does not always stand (the
    page faults of assay.core.cells).  The rule judges it all the same, so a
    real loss stays a finding, and the finding gives the counts.  But a count
    that does not stand writes no row and lowers none.

    An exact row has one false alarm.  A change of a large reservation of the
    allocator moves the addresses of its memory, and a cell can then take one
    page more with no defect.  The finding shows this page, and the owner
    decides.

Findings
    Each finding is an error.  It names the cell, and the command that
    measures this cell alone when that can tell more.
      worse          the value is above the row and its noise
      many           the value is in the noise of the row, but it is one of
                     many small losses of the kind (assay.core.cells)
      absent         no run of a measured cell gives the kind of a row
      gone           the program has no cell with the name of a row
      skipped        the host does not run a cell, with a row or with none
      failed         a run of a cell failed, also for a cell with no row
      no-program     a build with no program, and a record or a row
      no-record      a build with a program and no record
      other-program  a record of a program that is not the one of the build
      few-runs       a record with less than RUNS runs for each cell
      no-cell        a record with no measured cell
      input          a record, a kind or a row that does not have its form
    A value with no row is no finding, because the next write gives it a row.
    One line tells how many such values the build has.

Write
    `guard write --rule RULE --build-dir DIR` gives each new value a row, and
    it lowers the row of each better value.  A value is better when it is
    below the row with its noise, so the noise of two runs writes no row.  A
    value with noise changes a row only when a second run agrees with it
    (Cost.is_confirmed()).  The host of a virtual machine can take the counter
    away inside a long call, and one such run would leave a row that no later
    program can reach.  The
    write takes the values of a record with no finding only.  Thus it never
    writes the values of an earlier program, and it never raises a row.  Make
    it only after a green round.  It takes no reason.

The raise of a named row
    Only the owner raises or removes a row, and the call names each such row:
        guard write --rule RULE --build-dir DIR --row 'KIND | CELL'...
                    --reason 'the owner, YYYY-MM-DD: WORDS'
    The write raises a named row with the finding worse or many, and it removes a
    named row with the finding absent or gone.  It changes no other row.  It
    refuses the call when a row with no name has a finding, so the words for
    one cell never cover a different one.  It also refuses a name with no
    finding, a failed cell and a skipped one.

The words of the owner
    A person can also edit a ledger by hand, and then the record breaks no
    row.  So `loop land` compares the ledgers of a change with the ones of its
    base commit (owner_rows()).  It refuses the change when a row is gone, or
    when a row is higher or removed with no new words of the owner.  Words are
    new when neither ledger held them in a commit of the history of the base,
    for a raise or for a removal (has_held_words() of assay.loop.land).  So a
    hand edit cannot copy the words of a different row or of an earlier one,
    and the rows of one call of the owner share their words.  Words that only
    look different are refused: each character is printable, and no two blanks
    stand together (has_owner_words()).  A line that starts with OWNER_MARK
    shows each raise and each removal with the old value, the new value and
    the words.  No tool can prove who wrote them, so a person reads these
    lines.

    The gate folds the rows that it wrote into the commit after that
    comparison, and the write runs the code of the change.  So `loop land`
    compares the two ledgers again after each accepted run (fold_refusal()).
    The gate only adds and lowers rows, so each other change is refused there,
    also one with words.

    Each row of a landed ledger has its form (parsed_ledger()), so no landing
    can stop the ones after it.  When the ledger of the base is damaged all the
    same, no comparison is possible.  The change can then repair it, and lines
    that start with NOT_COMPARED show each line that the repair changes.  The
    landing knows only the KINDS of main, so a new kind needs two landings.
    The first one brings its line in KINDS, and the second one the program.

    These changes give no line:
      * A new row that a person writes by hand can be too high.  It stays
        until the next round that writes, and that write lowers it.
      * A change of KINDS, of CONFIGURATION or of the judge itself lets more
        pass.  Only a reader of the code sees it.
      * The gate measures the last commit of a batch.  So the gain of one
        request can hide the loss of another one in the same batch.  Main does
        not get worse, but the loss has no finding.

Complexity: linear in the values and the rows, and one read of the program.

`guard selftest tests.guard.engines.buildsys.test_cell_budgets` does a test of the module.
"""

import re
from collections.abc import Collection, Mapping, Sequence
from dataclasses import dataclass, replace
from functools import partial

from assay.core import cells as cell_record
from assay.core import configuration as build_config
from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core import rows as rows_grammar
from assay.guard.engines.buildsys.runner import BuildContext
from assay.guard.engines.meta import runner as meta_runner
from assay.loop.cells import RUNS, fault_rows

MEMORY_RULE = "alloc-memory"
WORK_RULE = "alloc-work"
DOOR_RULE = "door-work"
# The configuration whose values have rows: Release at x86-64-v3, which each host of the gate builds and runs.
CONFIGURATION = "x86_64-release-v3"
MEASURED_REASON = "the measure of the landing gate"
OWNER_REASON = re.compile(r"the owner, 20[0-9]{2}-(0[1-9]|1[0-2])-(0[1-9]|[12][0-9]|3[01]): \S.*")
OWNER_FORM = "--row 'KIND | CELL'... --reason 'the owner, YYYY-MM-DD: WORDS'"
# The start of the reason of a removed row, before the words of the owner (the rows).
REMOVED = "removed by "
# The start of the line of a row that the owner raised or removed (the words of the owner).
OWNER_MARK = "RAISED BY THE OWNER"
# The start of the line of a ledger whose base is damaged (the words of the owner).
NOT_COMPARED = "NOT COMPARED WITH THE BASE"
# The findings whose rows the owner can raise, and those whose rows the owner can change (the raise of a named row).
RAISED_KINDS = frozenset({"worse", "many"})
OWNER_KINDS = RAISED_KINDS | {"absent", "gone"}
LEDGER_COMMENT = (
    "# The ledger of the rule {rule}: the value of each kind of each cell of {what}, which no change passes.\n"
    "# The landing gate gives a new cell its rows, and it lowers the row of a better value.  Only the owner raises or\n"
    "# removes a row, with the reason 'the owner, YYYY-MM-DD: WORDS'.  A removed row stays, and its reason starts with\n"
    "# 'removed by'.  loop land refuses a row that a person raised or deleted by hand.\n"
    "# `python3 utils/bin/guard explain {rule}` tells the rule.\n"
)


# The kinds of the record that each rule judges, with the cost of each one.
KINDS: Mapping[str, Mapping[str, cell_record.Cost]] = {
    rule: {kind: cell_record.COSTS[kind] for kind in kinds}
    for rule, kinds in {
        MEMORY_RULE: (
            "memory.peak",
            "memory.mapped-peak",
            "memory.held-0s",
            "memory.held-1s",
            "memory.held-5s",
            "memory.held-10s",
            "memory.step-bytes",
            "work.mappings",
        ),
        WORK_RULE: (
            cell_record.FAULTS,
            "work.system-calls",
            "work.take-instructions",
            "work.give-instructions",
            "work.round-instructions",
            "work.step-calls",
            "work.claimed-chunks",
        ),
        DOOR_RULE: ("work.shard-instructions", "work.call-instructions", "code.instructions"),
    }.items()
}
# The suite whose record each rule judges, and the words for its cells in the head of a ledger.
SUITES: Mapping[str, cell_record.Suite] = {rule: suite for suite in cell_record.SUITES for rule in suite.rules}
CELL_WORDS: Mapping[str, str] = {
    cell_record.ALLOC.name: "the allocator",
    cell_record.DOOR.name: "the loops and the channels",
}
# The kinds of the record with no row.  The live bytes are a fact of a cell, and the program itself compares them with
# the name of the cell.  The compacted pages are a fact of the host.
FACTS = frozenset({"memory.live-peak", cell_record.COMPACTED})


class Refusal(Exception):
    """An input that a rule cannot judge: the kind and the message of its finding, and its line in the ledger."""

    def __init__(self, kind: str, message: str, line: int = 0) -> None:
        """Hold the parts of the finding."""
        super().__init__(message)
        self.kind = kind
        self.line = line


@dataclass(frozen=True, slots=True)
class Broken:
    """One row that the record breaks: the kind of the finding, the row, its message, and the value when it is there."""

    kind: str
    entry: rule_ledger.Entry
    message: str
    value: float = 0.0

    @property
    def name(self) -> str:
        """The name of the row in a call of the owner (the raise of a named row)."""
        return f"{self.entry.key.kind}{rows_grammar.SEPARATOR}{self.entry.key.entity}"


def number_text(value: float) -> str:
    """Return a value with a comma between each three digits, and with at most two decimals."""
    return f"{int(value) if float(value).is_integer() else round(value, 2):,}"


def is_raise_reason(reason: str) -> bool:
    """Tell if a reason is the words of the owner for a raise, with no hidden character and no double blank."""
    return OWNER_REASON.fullmatch(reason) is not None and reason.isprintable() and "  " not in reason


def is_removed(reason: str) -> bool:
    """Tell if a reason holds the words of the owner for the removal of a row (the rows)."""
    return reason.startswith(REMOVED) and is_raise_reason(reason.removeprefix(REMOVED))


def has_owner_words(reason: str) -> bool:
    """Tell if a reason holds the words of the owner, for a raise or for a removal."""
    return is_raise_reason(reason.removeprefix(REMOVED))


def ledger_comment(rule_id: str) -> str:
    """Return the head comment of the ledger of a rule."""
    return LEDGER_COMMENT.format(rule=rule_id, what=CELL_WORDS[SUITES[rule_id].name])


def measure_command(rule_id: str, context: BuildContext, cell: str = "") -> str:
    """Return the command that writes the record of a rule in the build, or that measures one cell alone."""
    suite = SUITES[rule_id]
    named = "" if suite is cell_record.ALLOC else f" --suite {suite.name}"
    alone = f" --cell {cell}" if cell else ""
    return f"python3 utils/bin/loop cells {context.shown(context.require_build())}{named}{alone}"


def require_configuration(rule_id: str, context: BuildContext) -> None:
    """Refuse a build of a different configuration (the configuration).

    Raises:
        NotApplicable: If the call gives no build, or the build does not have the configuration CONFIGURATION
        Refusal: If the configuration cannot be read
    """
    context.require_build()
    try:
        name = context.configuration().name
    except build_config.ConfigurationError as problem:
        raise Refusal("input", f"the configuration of the build cannot be read: {problem}") from None
    if name != CONFIGURATION:
        raise meta_runner.NotApplicable(f"{rule_id} judges only a build of {CONFIGURATION}, and this build is {name}")


def read_cells(rule_id: str, context: BuildContext, has_rows: bool) -> cell_record.Cells:
    """Read the record that a rule judges in the build, and refuse a record that proves nothing about its program.

    Args:
        rule_id: The rule
        context: The context of the engine
        has_rows: True when the ledger of the rule has a row

    Raises:
        NotApplicable: If the build has no program and no record, and the ledger has no row
        Refusal: If the record is not there, does not read or does not measure the program of the build three times
    """
    build, suite = context.require_build(), SUITES[rule_id]
    program, command = build / suite.program, measure_command(rule_id, context)
    try:
        record = cell_record.read_record(build, suite)
        digest = cell_record.digest_of(program) if program.is_file() else ""
    except (cell_record.CellError, OSError) as problem:
        raise Refusal("input", f"{problem}.  Write the record again: {command}") from None
    if not digest:
        if record is None and not has_rows:
            raise meta_runner.NotApplicable(f"the build has no program {suite.program}, and no cell has a row")
        raise Refusal(
            "no-program", f"the build has no program {suite.program}.  Build it, and measure its cells: {command}"
        )
    if record is None:
        raise Refusal("no-record", f"the build has no {suite.record}.  Measure its cells: {command}")
    if record.program != digest:
        raise Refusal(
            "other-program",
            f"{suite.record} holds the cells of a program that is not the present {suite.program} of the build.  "
            f"Measure the cells again: {command}",
        )
    if record.runs < RUNS:
        raise Refusal(
            "few-runs",
            f"{suite.record} holds {record.runs} runs of each cell, and the rule needs {RUNS}.  Measure the cells "
            f"again: {command}",
        )
    if not record.values:
        reasons = [f"{cell}: {reason}" for cell, reason in sorted({**record.skipped, **record.failed}.items())]
        first = f"  The first one is {reasons[0]}." if reasons else ""
        raise Refusal("no-cell", f"the record holds no measured cell.{first}  Measure the cells again: {command}")
    unknown = {kind for kinds in record.values.values() for kind in kinds} - FACTS
    for rule in suite.rules:
        unknown -= KINDS[rule].keys()
    if unknown:
        raise Refusal("input", f"the program gives the kind {min(unknown)}, and no rule judges it.  Add it to KINDS")
    return record


def row_values(rule_id: str, ledger: rule_ledger.Ledger) -> dict[rule_ledger.Key, float]:
    """Return the number of each row, and refuse a row that does not have its form (the rows).

    Raises:
        Refusal: If a row has a path, an unknown kind, no number, or a reason of a different form
    """
    kinds = KINDS[rule_id]
    values: dict[rule_ledger.Key, float] = {}
    for key, entry in ledger.base.items():
        if key.path or isinstance(entry.value, str):
            raise Refusal(
                "input",
                f"a row of {rule_id} is `- | KIND | VALUE | CELL | REASON`, and VALUE is one number",
                entry.line,
            )
        if key.kind not in kinds:
            raise Refusal(
                "input",
                f"the kind {key.kind} is not in KINDS of {rule_id}, which holds {', '.join(sorted(kinds))}.  A new kind "
                f"needs two landings: first its line in KINDS, then the program that gives it",
                entry.line,
            )
        if entry.reason != MEASURED_REASON and not has_owner_words(entry.reason):
            raise Refusal(
                "input",
                f"the row {key.kind} of {key.entity} has the reason {entry.reason!r}.  Only the gate and the owner "
                f"change a row, so its reason is '{MEASURED_REASON}' or 'the owner, YYYY-MM-DD: WORDS'",
                entry.line,
            )
        values[key] = entry.value
    return values


def broken_rows(
    rule_id: str, context: BuildContext, record: cell_record.Cells, ledger: rule_ledger.Ledger
) -> list[Broken]:
    """Compare each row with the record, and return each row that the record breaks (the findings).

    The rows of a failed cell are not in the result, because the failure is a finding of its own.  A removed row with
    no value is not in it either (the rows).  Complexity: O(r log r) for r rows.

    Raises:
        Refusal: If a row does not have its form
    """
    values, moved = row_values(rule_id, ledger), cell_record.unsettled(record, fault_rows(ledger))
    small = {
        kind: cell_record.small_losses(
            kind, measured, {key.entity: row for key, row in values.items() if key.kind == kind}
        )
        for kind, measured in cell_record.values_by_kind(record).items()
        if kind in KINDS[rule_id]
    }
    found: list[Broken] = []
    for key in sorted(values, key=lambda item: (item.entity, item.kind)):
        entry, row, cell, cost = ledger.base[key], number_text(values[key]), key.entity, KINDS[rule_id][key.kind]
        alone = f"Measure this cell alone: {measure_command(rule_id, context, cell)}"
        is_measured = key.kind in record.values.get(cell, {})
        if cell in record.failed or (is_removed(entry.reason) and not is_measured):
            continue
        if cell in record.skipped:
            message = (
                f"the host does not run the cell {cell}, whose row {key.kind} is {row} {cost.unit}: "
                f"{record.skipped[cell]}.  Give the host this condition.  {alone}"
            )
            found.append(Broken("skipped", entry, message))
        elif cell not in record.values:
            message = (
                f"the program has no cell {cell}, whose row {key.kind} is {row} {cost.unit}.  Give the program its "
                f"cell again.  Only the owner removes this row"
            )
            found.append(Broken("gone", entry, message))
        elif not is_measured:
            notes = " / ".join(record.notes.get(cell, ())) or "the program gives no reason"
            message = (
                f"no run of the cell {cell} gives {key.kind}, whose row is {row} {cost.unit}: {notes}.  Give the cell "
                f"this value again.  Only the owner removes this row.  {alone}"
            )
            found.append(Broken("absent", entry, message))
        elif (value := cost.value_of(record.values[cell][key.kind])) > cost.limit_of(values[key]) or (
            cost.many == 1 and cell in small[key.kind]
        ):
            message = (
                f"the cell {cell} is worse: {key.kind} is {number_text(value)} {cost.unit}, "
                f"{number_text(value - values[key])} more than its row of {row}.  Correct the change.  Only the owner "
                f"raises this row.  {alone}"
            )
            if key.kind == cell_record.FAULTS and cell in moved:
                message += f".  The count does not stand, because {moved[cell]}"
            found.append(Broken("worse", entry, message, value))
        elif cell in small[key.kind]:
            message = (
                f"{len(small[key.kind])} cells have a value of {key.kind} that is one or more above their rows, and "
                f"noise does that to less than {cost.many}.  So the change makes the path of all of them longer.  The "
                f"cell {cell} gives {number_text(value)} {cost.unit}, and its row is {row}.  Correct the change.  Only "
                f"the owner raises this row"
            )
            found.append(Broken("many", entry, message, value))
    return found


def unmeasured_cells(
    rule_id: str, context: BuildContext, record: cell_record.Cells, ledger: rule_ledger.Ledger
) -> list[tuple[str, str, str]]:
    """Return the kind, the cell and the message of each failed cell, and of each skipped cell with no row.

    A skipped cell with a row is in broken_rows().  One with no row is a finding too, because it would have no limit as
    long as the host skips it.
    """
    alone = {cell: measure_command(rule_id, context, cell) for cell in (*record.failed, *record.skipped)}
    has_row = {key.entity for key in ledger.base}
    failed = [
        ("failed", cell, f"a run of the cell {cell} failed: {reason}.  Measure this cell alone: {alone[cell]}")
        for cell, reason in sorted(record.failed.items())
    ]
    return failed + [
        (
            "skipped",
            cell,
            (
                f"the host does not run the cell {cell}, which has no row: {reason}.  A cell with no row has no limit.  "
                f"Give the host this condition.  Measure this cell alone: {alone[cell]}"
            ),
        )
        for cell, reason in sorted(record.skipped.items())
        if cell not in has_row
    ]


def measured_values(rule_id: str, record: cell_record.Cells) -> dict[rule_ledger.Key, tuple[float, cell_record.Cost]]:
    """Return each value of the kinds of a rule with its cost, by the key of its row.  Complexity: linear in them."""
    return {
        rule_ledger.Key("", kind, cell): (cost.value_of(kinds[kind]), cost)
        for cell, kinds in record.values.items()
        for kind, cost in KINDS[rule_id].items()
        if kind in kinds
    }


def cell_findings(rule_id: str, context: BuildContext) -> list[check_report.Finding]:
    """Judge the record of the build against the rows of a rule (the findings).

    Raises:
        NotApplicable: If the rule does not apply to the build
    """
    shown = rule_ledger.shown_path(rule_id)
    try:
        require_configuration(rule_id, context)
        ledger = rule_ledger.read(context.rule or rule_ledger.rule_of(rule_id), context.root)
        record = read_cells(rule_id, context, bool(ledger.base))
        broken = broken_rows(rule_id, context, record, ledger)
    except Refusal as refusal:
        return [check_report.Finding("error", shown, refusal.line, rule_id, str(refusal), refusal.kind)]
    except (rows_grammar.RowsError, OSError) as problem:
        line = getattr(problem, "line", 0)
        return [check_report.Finding("error", shown, line, rule_id, f"the ledger cannot be read: {problem}", "input")]
    fresh = len(measured_values(rule_id, record).keys() - ledger.base.keys())
    if fresh:
        check_report.write_line(f"{rule_id}: {fresh} values have no row.  The write after a green round adds them")
    findings = [
        check_report.Finding("error", shown, 0, rule_id, message, kind, cell)
        for kind, cell, message in unmeasured_cells(rule_id, context, record, ledger)
    ]
    return findings + [
        check_report.Finding("error", shown, item.entry.line, rule_id, item.message, item.kind, item.entry.key.entity)
        for item in broken
    ]


def record_for_write(
    rule_id: str, context: BuildContext, ledger: rule_ledger.Ledger, named: Collection[str] = ()
) -> tuple[cell_record.Cells, dict[str, Broken]]:
    """Return the record and each broken row by its name, and refuse a finding that the owner did not name.

    Args:
        rule_id: The rule
        context: The context of the engine
        ledger: The ledger before the write
        named: The names of the rows that the owner raises or removes

    Raises:
        NotApplicable: If the rule does not apply to the build
        rule_ledger.LedgerError: If the record proves nothing, a cell failed, or a row with no name is broken
    """
    try:
        require_configuration(rule_id, context)
        record = read_cells(rule_id, context, bool(ledger.base))
        broken = {item.name: item for item in broken_rows(rule_id, context, record, ledger)}
    except Refusal as refusal:
        raise rule_ledger.LedgerError(str(refusal)) from None
    stops = [message for _, _, message in unmeasured_cells(rule_id, context, record, ledger)]
    stops += [item.message for name, item in broken.items() if name not in named or item.kind not in OWNER_KINDS]
    if stops:
        raise rule_ledger.LedgerError(f"{len(stops)} findings stop the write.  The first one: {stops[0]}")
    return record, broken


def cell_written(
    rule_id: str, context: BuildContext, ledger: rule_ledger.Ledger, reason: str | None
) -> rule_ledger.Ledger:
    """Return the ledger with a row for each new value and a lower row for each better one (the write).

    A removed row whose value came back gets the reason of the gate (the rows).  A count of page faults that does not
    stand changes no row.

    Raises:
        NotApplicable: If the rule does not apply to the build
        rule_ledger.LedgerError: If the call gives a reason, or a finding stops the write
    """
    if reason is not None:
        raise rule_ledger.LedgerError(f"a reason belongs to the rows that the owner names: give {OWNER_FORM}")
    record, _ = record_for_write(rule_id, context, ledger)
    base, moved = dict(ledger.base), cell_record.unsettled(record, fault_rows(ledger))
    for key, (value, cost) in measured_values(rule_id, record).items():
        is_moved = key.kind == cell_record.FAULTS and key.entity in moved
        if is_moved or not cost.is_confirmed(record.values[key.entity][key.kind]):
            continue
        entry = base.get(key)
        if entry is None or cost.limit_of(value) < float(entry.value):
            base[key] = rule_ledger.Entry(key, value, MEASURED_REASON)
        elif is_removed(entry.reason):
            base[key] = replace(entry, reason=MEASURED_REASON)
    return replace(ledger, base=base, comment=ledger_comment(rule_id))


def cell_raised(
    rule_id: str, context: BuildContext, ledger: rule_ledger.Ledger, items: Sequence[str], reason: str
) -> rule_ledger.Ledger:
    """Return the ledger with each named row raised or removed, and each other row as it is (the raise of a named row).

    Raises:
        NotApplicable: If the rule does not apply to the build
        rule_ledger.LedgerError: If the reason does not have the form of the owner, a row with no name or a cell has a
            finding, or a named row has none
    """
    if not is_raise_reason(reason):
        raise rule_ledger.LedgerError(f"only the owner raises or removes a row, in the form {OWNER_FORM}")
    _, broken = record_for_write(rule_id, context, ledger, items)
    base = dict(ledger.base)
    for name in dict.fromkeys(items):
        item = broken.get(name)
        if item is None:
            raise rule_ledger.LedgerError(f"the row '{name}' has no finding.  Name each row that has one: {OWNER_FORM}")
        row = number_text(float(item.entry.value))
        if item.kind in RAISED_KINDS:
            base[item.entry.key] = rule_ledger.Entry(item.entry.key, item.value, reason)
            change = f"raises the row '{name}' from {row} to {number_text(item.value)}"
        else:
            base[item.entry.key] = replace(item.entry, reason=f"{REMOVED}{reason}")
            change = f"removes the row '{name}', which was {row}"
        check_report.write_line(f"{rule_id}: the owner {change}")
    return replace(ledger, base=base, comment=ledger_comment(rule_id))


@dataclass(frozen=True, slots=True)
class OwnerRow:
    """One row that the owner raised or removed: its line, and the words with no REMOVED (the words of the owner)."""

    line: str
    words: str


def parsed_ledger(rule_id: str, text: str) -> rule_ledger.Ledger:
    """Return the ledger of a text, and refuse a text that does not read or a row with no form (the rows).

    Raises:
        ValueError: If the text does not obey the schema of a ledger, or a row does not have its form
    """
    shown = rule_ledger.shown_path(rule_id)
    ledger = rule_ledger.parse(text, shown, rule_id, rule_registry.Policy.BASELINE)
    try:
        row_values(rule_id, ledger)
    except Refusal as refusal:
        raise rule_ledger.LedgerError(f"{shown}:{refusal.line}: {refusal}") from None
    return ledger


def looser_rows(
    rule_id: str, before: rule_ledger.Ledger, after: rule_ledger.Ledger
) -> tuple[list[OwnerRow], list[str]]:
    """Return each raise and each removal with words, and the text of each other row that lets more pass than before.

    A removal with a different value is one of the others, because its line would hide the value.  So is a new row with
    words, because a new row takes nothing from the owner.  Complexity: O(r log r) for the r rows.
    """
    found: list[OwnerRow] = []
    others: list[str] = []
    for key, old in sorted(before.base.items(), key=lambda item: (item[0].entity, item[0].kind)):
        new, kept = after.base.get(key), float(old.value)
        name, row = f"{key.kind} of {key.entity}", number_text(kept)
        if new is None:
            others.append(f"the row {name}, which was {row}, is gone")
            continue
        value, is_gone = float(new.value), is_removed(new.reason)
        if is_gone and value != kept:
            others.append(f"the removed row {name} goes from {row} to {number_text(value)}, and it must keep its value")
        elif value <= kept and (not is_gone or is_removed(old.reason)):
            continue
        elif has_owner_words(new.reason):
            limit = "no limit" if is_gone else number_text(value)
            line = f"{OWNER_MARK} {rule_id}: {name} from {row} to {limit}: {new.reason}"
            found.append(OwnerRow(line, new.reason.removeprefix(REMOVED)))
        else:
            others.append(f"the row {name} goes from {row} to {number_text(value)} with the reason '{new.reason}'")
    for key in sorted(after.base.keys() - before.base.keys()):
        if after.base[key].reason != MEASURED_REASON:
            others.append(f"the new row {key.kind} of {key.entity} does not have the reason '{MEASURED_REASON}'")
    return found, others


def owner_rows(rule_id: str, before: rule_ledger.Ledger, after: rule_ledger.Ledger) -> tuple[OwnerRow, ...]:
    """Return each row that the owner raised or removed between two ledgers (the words of the owner).

    The caller finds out if the words are new.

    Raises:
        rule_ledger.LedgerError: If a row lets more pass with no words of the owner, or a removal changes a value
    """
    found, others = looser_rows(rule_id, before, after)
    if others:
        raise rule_ledger.LedgerError(
            f"the ledger of {rule_id} lets more pass with no words of the owner, in {len(others)} rows.  The first "
            f"one: {others[0]}.  Correct the change.  Only the owner raises or removes a row: guard write --rule "
            f"{rule_id} --build-dir DIR {OWNER_FORM}"
        )
    return tuple(found)


def fold_refusal(rule_id: str, before: rule_ledger.Ledger, after: rule_ledger.Ledger) -> str:
    """Return why the ledger that the gate folded is refused, or "" when it only adds and lowers rows.

    Args:
        rule_id: The rule of the two ledgers
        before: The ledger of the commit that the gate got
        after: The ledger of the commit that the gate gives
    """
    found, others = looser_rows(rule_id, before, after)
    texts = [*others, *(row.line for row in found)]
    if not texts:
        return ""
    return (
        f"the write of the gate lets more pass in {len(texts)} rows of {rule_id}, and the gate only adds and lowers "
        f"rows.  The first one: {texts[0]}.  Correct the code of the write"
    )


def member_of(rule_id: str) -> meta_runner.Member:
    """Return the functions of a rule for the runners."""
    return meta_runner.Member(
        partial(cell_findings, rule_id), partial(cell_written, rule_id), raised=partial(cell_raised, rule_id)
    )


# The keys are text, because assay.guard.engines.meta.runner reads the keys of the table with no import.
RULES = {
    "alloc-memory": member_of(MEMORY_RULE),
    "alloc-work": member_of(WORK_RULE),
    "door-work": member_of(DOOR_RULE),
}
