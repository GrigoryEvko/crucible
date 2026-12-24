"""cell budgets — no measured value of a cell of the allocator goes above its row.

Rules
    `loop cells BUILD_DIR` runs the program bench_alloc_cells of a build, and
    it writes the record of its cells (assay.core.cells).  Two rules judge
    that record, and KINDS gives the kinds of each one:
      alloc-memory  the peak of the memory, the peak of the address space, the
                    memory that a cell keeps after its work, and the mappings
      alloc-work    the page faults, the system calls, and the user
                    instructions of a take, of a give and of a round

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

A value
    Most kinds are exact: each run of one program gives the same number.  The
    value of such a kind is the largest of the runs, so one run above the row
    is a finding.  The host adds some page faults and some instructions to a
    run, and it takes none away.  The value of such a kind is the smallest of
    the runs, and KINDS gives the noise that it can have above its row.

    An exact row has one false alarm.  A change of a large reservation of the
    allocator moves the addresses of its memory, and a cell can then take one
    page more with no defect.  The finding shows this page, and the owner
    decides.

Findings
    Each finding is an error.  It names the cell, and the command that
    measures this cell alone when that can tell more.
      worse          the value is above the row and its noise
      absent         no run of a measured cell gives the kind of a row
      gone           the program has no cell with the name of a row
      skipped        the host does not run the cell of a row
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
    below the row with its noise, so the noise of two runs writes no row.  The
    write takes the values of a record with no finding only.  Thus it never
    writes the values of an earlier program, and it never raises a row.  Make
    it only after a green round.  It takes no reason.

The raise of a named row
    Only the owner raises or removes a row, and the call names each such row:
        guard write --rule RULE --build-dir DIR --row 'KIND | CELL'...
                    --reason 'the owner, YYYY-MM-DD: WORDS'
    The write raises a named row with the finding worse, and it removes a
    named row with the finding absent or gone.  It changes no other row.  It
    refuses the call when a row with no name has a finding, so the words for
    one cell never cover a different one.  It also refuses a name with no
    finding, a failed cell and a skipped one.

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
from assay.core import report as check_report
from assay.core import rows as rows_grammar
from assay.guard.engines.buildsys.runner import BuildContext
from assay.guard.engines.meta import runner as meta_runner
from assay.loop.cells import PROGRAM, RUNS

MEMORY_RULE = "alloc-memory"
WORK_RULE = "alloc-work"
# The configuration whose values have rows: Release at x86-64-v3, which each host of the gate builds and runs.
CONFIGURATION = "x86_64-release-v3"
MEASURED_REASON = "the measure of the landing gate"
OWNER_REASON = re.compile(r"the owner, 20[0-9]{2}-(0[1-9]|1[0-2])-(0[1-9]|[12][0-9]|3[01]): \S.*")
OWNER_FORM = "--row 'KIND | CELL'... --reason 'the owner, YYYY-MM-DD: WORDS'"
# The findings whose rows the owner can change (the raise of a named row).
OWNER_KINDS = frozenset({"worse", "absent", "gone"})
LEDGER_COMMENT = (
    "# The ledger of the rule {rule}: the value of each kind of each cell of the allocator, which no change passes.\n"
    "# The landing gate gives a new cell its rows, and it lowers the row of a better value.  Only the owner raises or\n"
    "# removes a row, with the reason 'the owner, YYYY-MM-DD: WORDS'.\n"
    "# `python3 utils/bin/guard explain {rule}` tells the rule.\n"
)


@dataclass(frozen=True, slots=True)
class Cost:
    """What a kind counts, and its noise: a share of the row and a fixed amount.  An exact kind has no noise."""

    unit: str
    share: float = 0.0
    amount: float = 0.0

    def value_of(self, runs: tuple[float, ...]) -> float:
        """Return the value of the runs: the smallest for a kind with noise, and the largest for an exact kind."""
        return min(runs) if self.share or self.amount else max(runs)

    def limit_of(self, row: float) -> float:
        """Return the largest value that a row lets pass."""
        return row * (1.0 + self.share) + self.amount


# The noise of the counter of the processor: two runs of one program differ by less, also on a crowded host.
INSTRUCTIONS = Cost("instructions", share=0.002, amount=1)
# The kinds of the record that each rule judges.
KINDS: Mapping[str, Mapping[str, Cost]] = {
    MEMORY_RULE: {
        "memory.peak": Cost("bytes"),
        "memory.mapped-peak": Cost("bytes"),
        "memory.held-0s": Cost("bytes"),
        "work.mappings": Cost("mappings"),
    },
    WORK_RULE: {
        "work.faults": Cost("page faults", amount=4),
        "work.system-calls": Cost("system calls"),
        "work.take-instructions": INSTRUCTIONS,
        "work.give-instructions": INSTRUCTIONS,
        "work.round-instructions": INSTRUCTIONS,
    },
}
# The kinds of the record with no row.  The live bytes are a fact of a cell, and the program itself compares them with
# the name of the cell.
FACTS = frozenset({"memory.live-peak"})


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


def measure_command(context: BuildContext, cell: str = "") -> str:
    """Return the command that writes the record of the build, or that measures one cell alone."""
    alone = f" --cell {cell}" if cell else ""
    return f"python3 utils/bin/loop cells {context.shown(context.require_build())}{alone}"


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


def read_cells(context: BuildContext, has_rows: bool) -> cell_record.Cells:
    """Read the record of the build, and refuse a record that proves nothing about the program of the build.

    Args:
        context: The context of the engine
        has_rows: True when the ledger of the rule has a row

    Raises:
        NotApplicable: If the build has no program and no record, and the ledger has no row
        Refusal: If the record is not there, does not read or does not measure the program of the build three times
    """
    build = context.require_build()
    program, command = build / PROGRAM, measure_command(context)
    try:
        record = cell_record.read_record(build)
        digest = cell_record.digest_of(program) if program.is_file() else ""
    except (cell_record.CellError, OSError) as problem:
        raise Refusal("input", f"{problem}.  Write the record again: {command}") from None
    if not digest:
        if record is None and not has_rows:
            raise meta_runner.NotApplicable(f"the build has no program {PROGRAM}, and no cell has a row")
        raise Refusal("no-program", f"the build has no program {PROGRAM}.  Build it, and measure its cells: {command}")
    if record is None:
        raise Refusal("no-record", f"the build has no {cell_record.RECORD_FILE}.  Measure its cells: {command}")
    if record.program != digest:
        raise Refusal(
            "other-program",
            f"{cell_record.RECORD_FILE} holds the cells of a program that is not the present {PROGRAM} of the build.  "
            f"Measure the cells again: {command}",
        )
    if record.runs < RUNS:
        raise Refusal(
            "few-runs",
            f"{cell_record.RECORD_FILE} holds {record.runs} runs of each cell, and the rule needs {RUNS}.  Measure "
            f"the cells again: {command}",
        )
    if not record.values:
        reasons = [f"{cell}: {reason}" for cell, reason in sorted({**record.skipped, **record.failed}.items())]
        first = f"  The first one is {reasons[0]}." if reasons else ""
        raise Refusal("no-cell", f"the record holds no measured cell.{first}  Measure the cells again: {command}")
    unknown = {kind for kinds in record.values.values() for kind in kinds} - FACTS
    for kinds in KINDS.values():
        unknown -= kinds.keys()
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
        if key.path or key.kind not in kinds or isinstance(entry.value, str):
            raise Refusal(
                "input",
                f"a row of {rule_id} is `- | KIND | VALUE | CELL | REASON`, with a number and with one of the kinds "
                f"{', '.join(sorted(kinds))}",
                entry.line,
            )
        if entry.reason != MEASURED_REASON and not OWNER_REASON.fullmatch(entry.reason):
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

    The rows of a failed cell are not in the result, because the failure is a finding of its own.  Complexity:
    O(r log r) for r rows.

    Raises:
        Refusal: If a row does not have its form
    """
    values = row_values(rule_id, ledger)
    found: list[Broken] = []
    for key in sorted(values, key=lambda item: (item.entity, item.kind)):
        entry, row, cell, cost = ledger.base[key], number_text(values[key]), key.entity, KINDS[rule_id][key.kind]
        alone = f"Measure this cell alone: {measure_command(context, cell)}"
        if cell in record.failed:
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
        elif key.kind not in record.values[cell]:
            notes = " / ".join(record.notes.get(cell, ())) or "the program gives no reason"
            message = (
                f"no run of the cell {cell} gives {key.kind}, whose row is {row} {cost.unit}: {notes}.  Give the cell "
                f"this value again.  Only the owner removes this row.  {alone}"
            )
            found.append(Broken("absent", entry, message))
        elif (value := cost.value_of(record.values[cell][key.kind])) > cost.limit_of(values[key]):
            message = (
                f"the cell {cell} is worse: {key.kind} is {number_text(value)} {cost.unit}, "
                f"{number_text(value - values[key])} more than its row of {row}.  Correct the change.  Only the owner "
                f"raises this row.  {alone}"
            )
            found.append(Broken("worse", entry, message, value))
    return found


def failed_cells(context: BuildContext, record: cell_record.Cells) -> dict[str, str]:
    """Return the message of the finding of each failed cell of the record."""
    return {
        cell: f"a run of the cell {cell} failed: {reason}.  Measure this cell alone: {measure_command(context, cell)}"
        for cell, reason in sorted(record.failed.items())
    }


def measured_values(rule_id: str, record: cell_record.Cells) -> dict[rule_ledger.Key, tuple[float, Cost]]:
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
        record = read_cells(context, bool(ledger.base))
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
        check_report.Finding("error", shown, 0, rule_id, message, "failed", cell)
        for cell, message in failed_cells(context, record).items()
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
        record = read_cells(context, bool(ledger.base))
        broken = {item.name: item for item in broken_rows(rule_id, context, record, ledger)}
    except Refusal as refusal:
        raise rule_ledger.LedgerError(str(refusal)) from None
    stops = list(failed_cells(context, record).values())
    stops += [item.message for name, item in broken.items() if name not in named or item.kind not in OWNER_KINDS]
    if stops:
        raise rule_ledger.LedgerError(f"{len(stops)} findings stop the write.  The first one: {stops[0]}")
    return record, broken


def cell_written(
    rule_id: str, context: BuildContext, ledger: rule_ledger.Ledger, reason: str | None
) -> rule_ledger.Ledger:
    """Return the ledger with a row for each new value and a lower row for each better one (the write).

    Raises:
        NotApplicable: If the rule does not apply to the build
        rule_ledger.LedgerError: If the call gives a reason, or a finding stops the write
    """
    if reason is not None:
        raise rule_ledger.LedgerError(f"a reason belongs to the rows that the owner names: give {OWNER_FORM}")
    record, _ = record_for_write(rule_id, context, ledger)
    base = dict(ledger.base)
    for key, (value, cost) in measured_values(rule_id, record).items():
        entry = base.get(key)
        if entry is None or cost.limit_of(value) < float(entry.value):
            base[key] = rule_ledger.Entry(key, value, MEASURED_REASON)
    return replace(ledger, base=base, comment=LEDGER_COMMENT.format(rule=rule_id))


def cell_raised(
    rule_id: str, context: BuildContext, ledger: rule_ledger.Ledger, items: Sequence[str], reason: str
) -> rule_ledger.Ledger:
    """Return the ledger with each named row raised or removed, and each other row as it is (the raise of a named row).

    Raises:
        NotApplicable: If the rule does not apply to the build
        rule_ledger.LedgerError: If the reason does not have the form of the owner, a row with no name or a cell has a
            finding, or a named row has none
    """
    if not OWNER_REASON.fullmatch(reason):
        raise rule_ledger.LedgerError(f"only the owner raises or removes a row, in the form {OWNER_FORM}")
    _, broken = record_for_write(rule_id, context, ledger, items)
    base = dict(ledger.base)
    for name in dict.fromkeys(items):
        item = broken.get(name)
        if item is None:
            raise rule_ledger.LedgerError(f"the row '{name}' has no finding.  Name each row that has one: {OWNER_FORM}")
        row = number_text(float(item.entry.value))
        if item.kind == "worse":
            base[item.entry.key] = rule_ledger.Entry(item.entry.key, item.value, reason)
            change = f"raises the row '{name}' from {row} to {number_text(item.value)}"
        else:
            del base[item.entry.key]
            change = f"removes the row '{name}', which was {row}"
        check_report.write_line(f"{rule_id}: the owner {change}")
    return replace(ledger, base=base, comment=LEDGER_COMMENT.format(rule=rule_id))


def member_of(rule_id: str) -> meta_runner.Member:
    """Return the functions of a rule for the runners."""
    return meta_runner.Member(
        partial(cell_findings, rule_id), partial(cell_written, rule_id), raised=partial(cell_raised, rule_id)
    )


# The keys are text, because assay.guard.engines.meta.runner reads the keys of the table with no import.
RULES = {"alloc-memory": member_of(MEMORY_RULE), "alloc-work": member_of(WORK_RULE)}
