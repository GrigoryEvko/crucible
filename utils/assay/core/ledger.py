"""The ledgers of the rules: utils/ledgers/RULE.txt, one reader and one writer for each policy.

File
    A ledger obeys the rows grammar of assay.core.rows:

        # The head comment (see the head comment).
        format 1
        rule RULE
        reason PREFIX | REASON
        PATH | KIND | VALUE | ENTITY | REASON

    The key of a row is PATH, KIND and ENTITY, and a key has one row.  The
    cell "-" is empty: a finding with no kind or no entity has "-" there.  A
    rule with the policy none has no ledger, and a ledger with no rows has no
    file.  A ledger holds one set of rows, and these rows judge each build of
    its rule.

    PATH is a path relative to the source root, a path of the build directory
    with the prefix @build/, or "-" for a row that names no file.  Key.path
    is "" for such a row.  In a ledger of a measured rule, a row of one
    configuration has the prefix @CONFIGURATION/ in place of @build/, or the
    PATH @CONFIGURATION in place of "-" (assay.core.meter, the configuration
    of a row).

Head comment
    The writer of a ledger owns its head comment.  A writer with a head
    text of its own gives the ledger that text on each write, with
    replace(ledger, comment=TEXT).  A head with an incorrect fact then
    goes at the next write.  Each other write keeps the head of
    the file, and a new ledger gets NEW_COMMENT.  Examples of a writer with
    a head text are the writers of the measured rules
    (assay.guard.engines.buildsys.cost_budgets) and of the rule
    instruction-total (assay.guard.engines.buildsys.cost_totals).

Policies
    A ledger fails only on a growth.  A value above its row is an error, and a
    value below its row passes.  A complete write lowers such a row (see the
    write), and the landing gate makes the complete write of each counted
    ledger (the reduce in assay.loop.gate).
    count     VALUE is a positive count.  A key with more findings than its
              row, or a file with a finding and no row, is an error.  A key
              with fewer findings than its row gives no finding.  REASON is
              optional.
    admit     VALUE is the word admit.  A finding with no row is an error.  A
              row that admits no finding gives no finding.  REASON is
              necessary.
    max       VALUE is a number in the unit of the rule.  The rule judges
              each value against its row, so compare() does not read this
              policy.  REASON is necessary.
    baseline  VALUE is a number, or BYTES/READERS.  A number with only
              digits reads as an int, which is accurate to 10^18.  A number
              with a decimal point reads as a float.  The rule judges its sum
              against the row, so compare() does not read this policy.
    A finding that a row of the policy count or admit admits gives no
    output.  `guard list --path FILE` prints the rows of a file.  A count row
    with a reason is a keep row: its reason tells why its findings stay.

Reason of a prefix
    A row `reason PREFIX | REASON` gives the reason of each count row of a
    path that PREFIX holds, in a ledger of the policy count.  A PREFIX with
    "/" as its last character holds each path that starts with it.  Each
    other PREFIX holds only the path that is equal to it.  When two rows hold
    a path, the longer PREFIX gives the reason.  The reason of a row of its
    own comes before the reason of a prefix.

    A count row that a reason row holds is a keep row, and the policy count
    applies to its counts.  The REASON names the step of the plan that
    removes the findings.  The reason rows come after the row of the rule
    and before the first entry row.  A reason row that holds no count row is
    an error.  A write removes each reason row that holds no count row of its
    result.  The reason rows are header rows.

A module outside the engines
    A legacy module that reads its own ledger gets its rule with rule_of(),
    reads the rows with read() and writes them with store().  A self-test
    gives read() and store() the path of a planted ledger.

An admit row of a count ledger
    A row of a count ledger can have the value admit.  It admits each
    finding of its key, as a row of the policy admit does, and its REASON is
    necessary.  A row that admits no finding of the build gives no finding.
    A complete write removes such a row.  A write keeps each other row with
    the value admit, and it adds no such row.

The write
    write() gives the ledger of a set of findings in one mode:
      lower   the default.  It refuses a count above its row, and a finding
              with no row.
      raise   it also writes a count above its row.  Use it only when the
              checker changed what it reports, and give the reason in the
              commit.  A call with a reason gives each row that it raises
              that reason, and each other row keeps its reason.
      admit   it also writes a count above its row, and a row for a finding
              with no row, each with the reason of the call.
    The counts of a write are complete or partial.  The counts of a rule that
    reads the tree are complete.  The largest count of each key over the
    builds of a reduce is complete too (the reduce).  A complete write lowers
    each count to its new value, and it removes each row that admits nothing.

    The counts of one build are partial, because one build cannot see the
    findings of a different build.  A partial write lowers no row, and it
    removes no row.  A count of the build above its row replaces the row only
    when the mode permits the increase.  So only the landing gate lowers the
    rows of a ledger that a build gives.

    A write reads no git history.  A change that moves a finding to a key
    with no row, such as a different file, raises the count of that key.
    Write it with the mode raise for the policy count, or with the mode
    admit and a reason for the policy admit.  Give the reason in the commit.

The paths
    A write can take a set of paths (`guard write --path PATH`).  It then
    writes only the rows of those paths, and it keeps each other row as it
    is: rows_of_paths() gives the rows that the write reads, and
    merged_paths() puts each other row back.  A write of the mode lower with
    a reason gives each row of the paths that it keeps that reason, and the
    count of the row does not change.

The reason of a row
    reasoned() gives the named rows of a ledger a new reason, and it changes
    no value and no other row (`guard write --row ITEM --reason TEXT`).
    Each item names exactly one row (named_keys()):
      * An item "PATH | ENTITY" names the row with that path and that
        entity, as the first and the fourth cell of the row give them.  "-"
        is an empty path or entity.  A path has no space, so the first " | "
        of an item ends its path.
      * Each other item names the row whose path or entity is the item.
      * A kind narrows the rows to that kind.
    An item that names no row is an error, so a typing error changes
    nothing and does not pass in silence.  An item that names more than one
    row is an error too: rows of different files can have one entity, and
    a file can have many rows, each with its own reason.  The error gives
    each row that the item names, so the caller can name one row.  A row of
    a max ledger names one item of one kind, so its path or its entity and
    its kind name it.  A row of a test has no path, so its item is its
    entity.  The write reads no build and no finding, so it applies to each
    policy with a ledger, also to a row whose value holds.

The reduce
    The count of a key of a ledger that a build gives is the largest count of
    the key over the configurations of the landing gate.  The gate gives one
    write a build of each such configuration (assay.loop.gate).  The write
    takes the largest count of each key over these builds (largest_counts()),
    and it is a complete write.  It lowers each row above that count, and it
    removes each row whose largest count is 0.

The merge
    merge() gives the ledger of two changes of one base: the change of the
    main branch (ours) and the change of a landing (theirs).  The landing
    gate calls it for a patch that does not apply as text (the merge of
    assay.loop.land).  It reads the three ledgers, and it refuses a ledger
    that is not in the form of render().  It takes the side that changed
    the head comment, each reason row and each entry row, by its key.  Two
    sides that make the same change agree.

    When the two sides change the count of one key of a count ledger, the
    merged count is ours plus theirs less the base.  Each side then keeps
    its own rise or fall.  A side that removes the row has the count 0 in
    that sum.  That count is the count of the two changes only
    when the two changes are independent.  A fall of main can remove the
    findings that a rise of the landing counted, so the merged count can be
    too high, and a count below its row gives no error.  merge() thus gives
    each such key, and the gate then runs the complete write of the reduce.
    A merged count of 0 or less removes the row.

    Two sides that change one count to the same value are one change or two
    changes, and the three texts cannot tell which (EqualChange).  The git
    merge driver of a rebase reads them as one change (AGREE), because a
    branch can hold a commit that main holds already in a folded copy.  The
    composition of two requests of the gate reads them as two changes
    (SUM): two requests that each raise a row from 1 to 2 need the row 3.
    In the mode SUM, the merged row of two summed counts whose reasons the
    two sides change differently holds the two reasons in their sorted
    order (merged_reason()), so the merge does not depend on which side is
    ours.  The rows then compose with no conflict.

    A row of a max ledger keeps the largest value of its item: a write of
    the policy max lowers no kept value and removes no row (the write of
    assay.core.budget).  When the two sides change one such row, each side
    keeps a row with a value at or above the value of the base, and one
    side or the two raise the value, the merged row is the row of the
    larger value, with the reason of its side.
    On equal values, ours gives the row.  The gate then judges the composed
    tree against that row, as it judges each other row.  Such a key is not
    a summed key.

    Each other change of one key by the two sides is a conflict: a value
    that is not a count, a reason in the mode AGREE, a row of a max ledger that one side
    lowers or removes or whose reason the two sides change with no raise,
    and a row of a ledger of the policy admit or baseline.  A conflict raises LedgerError, and the landing refuses the
    patch.

`guard write --rule ID` writes the ledger of a rule.  `guard selftest
tests.core.test_ledger` does a test of the module.
"""

import enum
from collections import Counter
from collections.abc import Callable, Collection, Iterable, Mapping, Sequence
from dataclasses import dataclass, field, replace
from pathlib import Path

from assay.core import report as check_report
from assay.core import rows as rows_grammar
from assay.core.paths import REPO_ROOT
from assay.core.registry import Policy, Rule

FORMAT = "1"
LEDGER_DIRECTORY = "utils/ledgers"
ADMIT_VALUE = "admit"
COUNT_MAXIMUM = 10**9
# The note that joins the reason of each new row of a kept row that a rename splits (the renames).
SPLIT_NOTE = (
    "The count is the bound of the row before the split of its key, and the first write that reads each unit of the "
    "row lowers it"
)
# The head comment of a ledger that write() makes.
NEW_COMMENT = (
    "# The ledger of the rule {rule}.  `python3 utils/bin/guard explain {rule}` tells the rule and its "
    "policy,\n# and `python3 utils/bin/guard write --rule {rule}` writes this file.\n"
)
# The first word of a row that gives the reason of each count row that a prefix holds (the reason of a prefix).
REASON_WORD = "reason"


class LedgerError(ValueError):
    """A ledger does not obey its schema, or a write refuses its findings."""


class WriteMode(enum.StrEnum):
    """The mode of a write (the write)."""

    LOWER = "lower"
    RAISE = "raise"
    ADMIT = "admit"


class EqualChange(enum.StrEnum):
    """How merge() reads two sides that change one count to the same value (the merge).

    AGREE reads them as one change, which the two sides hold.  SUM reads them as two changes, so the merged count is
    the base plus the change of each side.
    """

    AGREE = "agree"
    SUM = "sum"


@dataclass(frozen=True, slots=True, order=True)
class Key:
    """The key of one ledger row: a path, a kind and an entity, each "" when it is empty."""

    path: str
    kind: str
    entity: str


@dataclass(frozen=True, slots=True)
class Entry:
    """One row: its key, its value (a count, the word admit, a number or BYTES/READERS), its reason and its line."""

    key: Key
    value: int | float | str
    reason: str
    line: int = 0


@dataclass(frozen=True, slots=True)
class RowReason:
    """A write of the reason of named rows (the reason of a row).

    `items` names the rows by their path or their entity, `kind` narrows them to one kind or is "" for each kind, and
    `reason` is the new reason of each named row.
    """

    items: tuple[str, ...]
    kind: str
    reason: str


@dataclass(frozen=True, slots=True)
class PrefixReason:
    """One row `reason PREFIX | REASON`: the prefix, the reason and the line (the reason of a prefix)."""

    prefix: str
    reason: str
    line: int = 0

    def holds(self, path: str) -> bool:
        """Return True when the prefix holds a path (the reason of a prefix)."""
        return path.startswith(self.prefix) if self.prefix.endswith("/") else path == self.prefix


@dataclass(frozen=True, slots=True)
class Ledger:
    """The rows of the ledger of one rule.

    `base` holds the entry rows by their keys, and `reasons` holds the reason rows (the reason of a prefix).
    """

    rule: str
    policy: Policy
    comment: str
    base: Mapping[Key, Entry] = field(default_factory=dict)
    reasons: tuple[PrefixReason, ...] = ()

    def expected(self) -> dict[Key, int]:
        """Return the count of each row of a count ledger, with no row of the value admit (an admit row of a count
        ledger).  Complexity: linear in the rows."""
        return base_counts(self.base)

    def admits(self) -> dict[Key, Entry]:
        """Return each row with the value admit of a count ledger (an admit row of a count ledger)."""
        if self.policy != Policy.COUNT:
            return {}
        return {key: entry for key, entry in self.base.items() if entry.value == ADMIT_VALUE}

    def reason_of(self, key: Key) -> str:
        """Return the reason of the row of a key, or "" for a key with no row and for a row with no reason."""
        entry = self.base.get(key)
        return entry.reason if entry is not None else ""

    def count_keys(self) -> set[Key]:
        """Return the key of each count row: each row with a count of a count ledger."""
        return set(base_counts(self.base)) if self.policy == Policy.COUNT else set()

    def idle_reasons(self) -> list[PrefixReason]:
        """Return each reason row that holds no count row (the reason of a prefix).

        Complexity: linear in the reason rows times the count rows.
        """
        paths = {key.path for key in self.count_keys()}
        return [item for item in self.reasons if not any(item.holds(path) for path in paths)]

    def line_of(self, key: Key) -> int:
        """Return the line of the row of a key, else the line of the first row of its path, else 0.

        A new entity of a file then points at the file.  Complexity: O(1) for a key with a row, else linear in the rows.
        """
        entry = self.base.get(key)
        if entry is not None:
            return entry.line
        return min((item.line for item in self.base.values() if item.key.path == key.path), default=0)


def ledger_path(rule_id: str, root: Path = REPO_ROOT) -> Path:
    """Return the file of the ledger of a rule."""
    return root / LEDGER_DIRECTORY / f"{rule_id}.txt"


def shown_path(rule_id: str) -> str:
    """Return the file of the ledger of a rule, relative to the source root."""
    return f"{LEDGER_DIRECTORY}/{rule_id}.txt"


def empty(rule: Rule) -> Ledger:
    """Return the ledger of a rule with no rows and the head comment of a new file."""
    return Ledger(rule.id, rule.policy, NEW_COMMENT.format(rule=rule.id))


def base_counts(base: Mapping[Key, Entry]) -> dict[Key, int]:
    """Return the count of each row of a count ledger, with no row of the value admit."""
    return {key: int(entry.value) for key, entry in base.items() if entry.value != ADMIT_VALUE}


def parse_value(policy: Policy, text: str, row: rows_grammar.Row) -> int | float | str:
    """Read the VALUE cell of an entry row for a policy.

    A row of the policy count can also have the value admit (an admit row of a count ledger).

    Raises:
        rows_grammar.RowsError: If the value does not have the form of the policy
    """
    if policy == Policy.COUNT:
        if text == ADMIT_VALUE:
            return ADMIT_VALUE
        count = rows_grammar.number(text, COUNT_MAXIMUM, row, "count")
        if count == 0:
            raise row.error("a count row has a count above 0.  Remove a row with no finding")
        return count
    if policy == Policy.ADMIT:
        if text != ADMIT_VALUE:
            raise row.error(
                f"the value of a row of the policy admit is the word {ADMIT_VALUE}, and this row has {text!r}"
            )
        return ADMIT_VALUE
    if policy == Policy.MAX:
        return rows_grammar.decimal(text, row, "value")
    if policy == Policy.BASELINE:
        bytes_text, slash, readers_text = text.partition("/")
        if slash:
            rows_grammar.number(bytes_text, COUNT_MAXIMUM * COUNT_MAXIMUM, row, "byte count")
            rows_grammar.number(readers_text, COUNT_MAXIMUM, row, "reader count")
            return text
        if text.isascii() and text.isdigit():
            # A sum of bytes or instructions is an integer.  A float holds an integer accurately only to 2^53.
            return rows_grammar.number(text, COUNT_MAXIMUM * COUNT_MAXIMUM, row, "baseline")
        return rows_grammar.decimal(text, row, "baseline")
    raise row.error(f"a rule with the policy {policy} has no ledger")


def parse(text: str, shown: str, rule_id: str, policy: Policy) -> Ledger:
    """Read the text of the ledger of one rule.

    Raises:
        rows_grammar.RowsError: If a line does not obey the grammar or the schema, or a key has a second row
    """
    all_rows = rows_grammar.parse(text, shown)
    comment = rows_grammar.head_comment(text)
    if (
        len(all_rows) < 2
        or all_rows[0].words != ("format", FORMAT)
        or all_rows[1].words != ("rule", rule_id)
        or all_rows[0].cells
        or all_rows[1].cells
    ):
        raise rows_grammar.RowsError(
            shown,
            all_rows[0].line if all_rows else 1,
            f"a ledger starts with the rows 'format {FORMAT}' and 'rule {rule_id}'",
        )
    base: dict[Key, Entry] = {}
    reasons: dict[str, PrefixReason] = {}
    is_header = True
    for row in all_rows[2:]:
        if len(row.words) == 2 and row.words[0] == REASON_WORD:
            reasons_row(row, policy, is_header, reasons)
            continue
        is_header = False
        if len(row.words) != 1 or len(row.cells) != 4:
            raise row.error("an entry row is 'PATH | KIND | VALUE | ENTITY | REASON', and a path has no space")
        key = Key(path_of_head(row.words[0]), row.cells[0], row.cells[2])
        if key in base:
            raise row.error(f"the key {key} has a second row.  The first is at line {base[key].line}")
        reason = row.cells[3]
        value = parse_value(policy, row.cells[1], row)
        if (policy in (Policy.ADMIT, Policy.MAX) or value == ADMIT_VALUE) and not reason:
            words = f" with the value {ADMIT_VALUE}" if policy == Policy.COUNT else ""
            raise row.error(f"a row of the policy {policy}{words} gives a reason")
        base[key] = Entry(key, value, reason, row.line)
    ledger = Ledger(rule_id, policy, comment, base, tuple(reasons.values()))
    idle = ledger.idle_reasons()
    if idle:
        raise rows_grammar.RowsError(
            shown,
            idle[0].line,
            f"the reason row of {idle[0].prefix} holds no count row.  Remove it, or write the ledger again with "
            f"`python3 utils/bin/guard write --rule {rule_id}`",
        )
    return ledger


def reasons_row(row: rows_grammar.Row, policy: Policy, is_header: bool, reasons: dict[str, PrefixReason]) -> None:
    """Read one row `reason PREFIX | REASON` into `reasons` (the reason of a prefix).

    Raises:
        rows_grammar.RowsError: If the row does not obey the reason of a prefix.  The ledger must have the policy
            count, and the row must come before the first entry row.  It must have one reason, and a new prefix
    """
    if policy != Policy.COUNT:
        raise row.error(f"only a ledger of the policy count has a reason row, and this ledger has the policy {policy}")
    if not is_header:
        raise row.error("a reason row comes after the row of the rule and before the first entry row")
    if len(row.cells) != 1 or not row.cells[0]:
        raise row.error("a reason row is 'reason PREFIX | REASON', with a reason")
    prefix = row.words[1]
    if prefix in reasons:
        raise row.error(f"the prefix {prefix} has a second reason row.  The first is at line {reasons[prefix].line}")
    reasons[prefix] = PrefixReason(prefix, row.cells[0], row.line)


def path_of_head(head: str) -> str:
    """Return the PATH of the head of an entry row: "" for the word "-"."""
    return "" if head == rows_grammar.EMPTY_CELL else head


def head_of_path(path: str) -> str:
    """Return the head word of the PATH of an entry row: "-" for a row that names no file."""
    return path or rows_grammar.EMPTY_CELL


def rule_of(rule_id: str) -> Rule:
    """Return the rule of the registry with an ID, for a legacy module that reads and writes its own ledger.

    Raises:
        LedgerError: If the registry has no such rule, or the rule has the policy none
        rows_grammar.RowsError: If the registry does not obey its schema
        OSError: If the registry cannot be read
    """
    from assay.core import registry as rule_registry

    rule = rule_registry.load().rules.get(rule_id)
    if rule is None:
        raise LedgerError(f"the registry {rule_registry.REGISTRY_PATH} has no rule {rule_id}")
    if rule.policy == Policy.NONE:
        raise LedgerError(f"the rule {rule_id} has the policy none, and such a rule has no ledger")
    return rule


def read(rule: Rule, root: Path = REPO_ROOT, file: Path | None = None) -> Ledger:
    """Read the ledger of a rule, or give an empty ledger when the rule has no file.

    Args:
        rule: The rule
        root: The source root of the file utils/ledgers/RULE.txt
        file: The file to read in place of that file, for a planted ledger of a self-test

    Raises:
        rows_grammar.RowsError: If the file does not obey its schema
        OSError: If the file exists and cannot be read
    """
    path = file if file is not None else ledger_path(rule.id, root)
    if not path.is_file():
        return empty(rule)
    shown = shown_path(rule.id) if file is None else str(file)
    return parse(path.read_text(encoding="utf-8"), shown, rule.id, rule.policy)


def value_text(value: int | float | str) -> str:
    """Return a value as the text of its cell, with no '.0' for a whole number."""
    if isinstance(value, float):
        return str(int(value)) if value.is_integer() else repr(value)
    return str(value)


def render(ledger: Ledger) -> str:
    """Return the text of a ledger: the head comment, the header rows and the entry rows, sorted.

    Complexity: O(r log r) for r rows.
    """
    header = [rows_grammar.render(["format", FORMAT]), rows_grammar.render(["rule", ledger.rule])]
    header += [
        rows_grammar.render([REASON_WORD, item.prefix], [item.reason])
        for item in sorted(ledger.reasons, key=lambda item: item.prefix)
    ]
    entries = [
        (
            (key.path, key.kind, key.entity),
            rows_grammar.render(
                [head_of_path(key.path)], [key.kind, value_text(entry.value), key.entity, entry.reason]
            ),
        )
        for key, entry in ledger.base.items()
    ]
    return rows_grammar.compose(ledger.comment, header, entries)


def store(ledger: Ledger, root: Path = REPO_ROOT, file: Path | None = None) -> bool:
    """Write a ledger, or remove its file when it has no row.  Return True when the file changed.

    Args:
        ledger: The ledger
        root: The source root of the file utils/ledgers/RULE.txt
        file: The file to write in place of that file, for a planted ledger of a self-test

    Raises:
        OSError: If the file cannot be written or removed
    """
    path = file if file is not None else ledger_path(ledger.rule, root)
    if not ledger.base:
        if path.exists():
            path.unlink()
            return True
        return False
    data = render(ledger).encode("utf-8")
    try:
        if path.read_bytes() == data:
            return False
    except FileNotFoundError:
        pass
    from assay.core import cache

    cache.write_atomic(path, data)
    return True


def key_of(finding: check_report.Finding) -> Key:
    """Return the ledger key of a finding."""
    return Key(finding.path, finding.kind, finding.entity)


def described(key: Key) -> str:
    """Return the kind and the entity of a key as words for a message."""
    parts = [part for part in (key.kind, key.entity) if part]
    return " ".join(parts) if parts else "the finding"


def compare(rule: Rule, ledger: Ledger, findings: Sequence[check_report.Finding]) -> list[check_report.Finding]:
    """Judge the findings of a rule against its ledger (the policies).

    The errors of the rule are its violations.  A warning of the rule passes
    with no change.  A finding that a row admits, a count below its row and a
    row that admits no finding give no finding (the policies).  Complexity:
    O(f log f + r) for f findings and r rows.

    Raises:
        LedgerError: If the policy of the rule is max or baseline, which the rule judges itself
    """
    if rule.policy in (Policy.MAX, Policy.BASELINE):
        raise LedgerError(f"the rule {rule.id} judges its ledger of the policy {rule.policy} itself")
    errors = [finding for finding in findings if finding.level == "error"]
    result = [finding for finding in findings if finding.level != "error"]
    if rule.policy == Policy.NONE:
        return result + errors
    by_key: dict[Key, list[check_report.Finding]] = {}
    for finding in errors:
        by_key.setdefault(key_of(finding), []).append(finding)
    if rule.policy != Policy.COUNT:
        return result + [item for key, items in sorted(by_key.items()) if key not in ledger.base for item in items]
    expected = ledger.expected()
    admits = ledger.admits()
    held = {key.path for key in expected} | {key.path for key in admits}
    for key, items in sorted(by_key.items()):
        allowed = expected.get(key, 0)
        if key in admits or len(items) <= allowed:
            continue
        said = (
            "and the ledger holds no row of the path.  A new path has no finding"
            if key.path not in held
            else f"and the ledger admits {allowed}.  A change can only lower a count"
        )
        result += [
            replace(
                finding, message=f"{finding.message}.  The path has {len(items)} findings of {described(key)}, {said}"
            )
            for finding in items
        ]
    return result


def largest_counts(builds: Iterable[Mapping[Key, int]]) -> dict[Key, int]:
    """Return the largest count of each key over the counts of some builds, with no zero count (the reduce).

    Complexity: linear in the counts of the builds.
    """
    largest: dict[Key, int] = {}
    for counts in builds:
        for key, count in counts.items():
            if count > largest.get(key, 0):
                largest[key] = count
    return largest


def write(
    rule: Rule,
    ledger: Ledger,
    findings: Sequence[check_report.Finding],
    mode: WriteMode = WriteMode.LOWER,
    reason: str | None = None,
    is_partial: bool = False,
) -> Ledger:
    """Return the ledger that admits the error findings of a rule (the write).

    Args:
        rule: The rule
        ledger: The ledger of the rule
        findings: The findings of the rule
        mode: The mode of the write
        reason: The reason of each new row and each raised count, necessary in the mode admit
        is_partial: The findings are those of one build, and the write lowers no row (the write)

    Raises:
        LedgerError: If the mode refuses a finding, the policy has no write here, or a necessary reason is missing

    Complexity: O(f log f + r) for f findings and r rows.
    """
    counts = Counter(key_of(finding) for finding in findings if finding.level == "error")
    return write_counts(rule, ledger, counts, mode, reason, is_partial)


def write_counts(
    rule: Rule,
    ledger: Ledger,
    counts: Mapping[Key, int],
    mode: WriteMode = WriteMode.LOWER,
    reason: str | None = None,
    is_partial: bool = False,
    is_kept: Callable[[str], bool] | None = None,
) -> Ledger:
    """Return the ledger that admits the count of each key, as write() does for the error findings of a rule.

    A module that counts its findings itself, such as the rule quarantine,
    writes its ledger with this function.  A partial write keeps each row,
    and it raises a row only in the mode raise or admit (the write).
    `is_kept` tells the path of a row that the write keeps as a partial write
    does, because its builds did not read each unit of the path.

    Raises:
        LedgerError: If the mode refuses a count, the policy has no write here, or a necessary reason is missing

    Complexity: O(k log k + r) for k counts and r rows.
    """
    if rule.policy in (Policy.NONE, Policy.MAX, Policy.BASELINE):
        raise LedgerError(f"the rule {rule.id} has the policy {rule.policy}, and its own module writes such a ledger")
    if mode == WriteMode.ADMIT and not reason:
        raise LedgerError("a write in the mode admit gives a reason with --reason TEXT")
    counts = {key: count for key, count in counts.items() if count > 0}
    base = ledger.base

    def is_partial_row(key: Key) -> bool:
        """Tell if the write keeps the row of a key as a partial write does."""
        return is_partial or (is_kept is not None and is_kept(key.path))

    if rule.policy == Policy.ADMIT:
        new_keys = sorted(key for key in counts if key not in base)
        if new_keys and mode != WriteMode.ADMIT:
            raise LedgerError(
                f"{len(new_keys)} findings of {rule.id} have no row, such as {new_keys[0].path} "
                f"({described(new_keys[0])}).  Fix them, or admit them with --admit --reason TEXT"
            )
        kept = {key: entry for key, entry in base.items() if is_partial_row(key) or key in counts}
        kept.update({key: Entry(key, ADMIT_VALUE, reason or "") for key in new_keys})
        return needed_reasons(replace(ledger, base=kept))
    # The rows with the value admit have no count (an admit row of a count ledger).  A write adds no such row, and a
    # complete write keeps each one that admits a finding.
    admits = {key: entry for key, entry in base.items() if entry.value == ADMIT_VALUE}
    kept_admits = {key: entry for key, entry in admits.items() if is_partial_row(key) or counts.get(key, 0) > 0}
    counts = {key: count for key, count in counts.items() if key not in admits}
    expected = base_counts(base)
    rises = sorted(key for key, count in counts.items() if count > expected.get(key, 0))
    if rises and mode == WriteMode.LOWER:
        first = rises[0]
        raise LedgerError(
            f"{len(rises)} counts of {rule.id} rose, such as {first.path} ({described(first)}) from "
            f"{expected.get(first, 0)} to {counts[first]}.  Remove the new findings.  Give --raise only when the "
            f"checker changed what it reports or a change moved a finding to a key with no row, or --admit with a "
            f"reason"
        )
    raised_keys = frozenset(rises)
    written = {
        key: Entry(key, count, reason if reason and key in raised_keys else base[key].reason if key in base else "")
        for key, count in counts.items()
    }
    for key, entry in base.items():
        if key in admits or not is_partial_row(key):
            continue
        if key not in written or int(entry.value) > int(written[key].value):
            written[key] = entry
    return needed_reasons(replace(ledger, base={**written, **kept_admits}))


@dataclass(frozen=True, slots=True)
class Rename:
    """One renamed key: the new key, the old key, a count for a kept row of a split or None, and a note (the renames)."""

    new: Key
    old: Key
    count: int | None = None
    note: str = ""


def renamed_rows(
    written: Ledger, before: Ledger, renames: Sequence[Rename], is_kept: Callable[[str], bool] | None = None
) -> Ledger:
    """Return the written ledger with each renamed row on its new key (the renames).

    `renames` maps each new key to its old key, such as a region of the rule quarantine whose entity became a tag.  A
    row that a build of the write measured keeps its measured count.  A new such row, whose key the ledger before the
    write does not hold, takes the reason of the row of its old key.

    `is_kept` tells the path of a row that the write keeps because no build of the write read each of its units (the
    unread units of assay.guard.engines.plugin.runner).  No build can then measure the new keys of such an old row, so
    the row moves.  With one new key, the new row gets the count and the reason of the old row.  With more than one,
    a split whose measured new rows sum to the old count keeps the measured counts and the old reason: the builds read
    each of its units.  Else each new row gets the count of its Rename, or else the old count as a bound, and the note
    of its Rename or else SPLIT_NOTE joins the old reason.  A measured count above that count stays.  The old row
    goes.  A partial write
    keeps each row, so it gets no `is_kept`, and its renames carry only the reasons.  Complexity: linear in the rows
    and the renames.
    """
    by_old: dict[Key, list[Rename]] = {}
    for rename in renames:
        by_old.setdefault(rename.old, []).append(rename)
    base = dict(written.base)
    for old, group in by_old.items():
        old_entry = before.base.get(old)
        if old_entry is None:
            continue
        is_moved = is_kept is not None and is_kept(old.path) and isinstance(old_entry.value, int)
        measured_of = {
            rename.new: entry.value
            for rename in group
            if (entry := base.get(rename.new)) is not None and isinstance(entry.value, int)
        }
        # A split whose measured new rows hold the whole old count needs no bound: the builds read each of its units.
        is_measured_split = (
            is_moved
            and len(group) > 1
            and all(rename.count is None for rename in group)
            and len(measured_of) == len(group)
            and sum(measured_of.values()) == old_entry.value
        )
        if is_measured_split:
            for rename in group:
                base[rename.new] = Entry(
                    rename.new, measured_of[rename.new], joined_reason(old_entry.reason, rename.note)
                )
            base.pop(old, None)
            continue
        for rename in group:
            entry = base.get(rename.new)
            if not is_moved:
                if entry is not None and rename.new not in before.base and old_entry.reason:
                    base[rename.new] = replace(entry, reason=joined_reason(old_entry.reason, rename.note))
                continue
            measured = entry.value if entry is not None and isinstance(entry.value, int) else 0
            if len(group) == 1 and rename.count is None:
                count, reason = int(old_entry.value), joined_reason(old_entry.reason, rename.note)
            else:
                bound = int(old_entry.value) if rename.count is None else rename.count
                count, reason = bound, joined_reason(old_entry.reason, rename.note or SPLIT_NOTE)
            base[rename.new] = Entry(rename.new, max(count, measured), reason)
        if is_moved:
            base.pop(old, None)
    return replace(written, base=base)


def rows_of_paths(ledger: Ledger, paths: Collection[str]) -> Ledger:
    """Return the ledger with only the rows of the paths, or the ledger itself for no path (the paths).

    Complexity: linear in the rows.
    """
    if not paths:
        return ledger
    return replace(ledger, base={key: entry for key, entry in ledger.base.items() if key.path in paths})


def merged_paths(
    ledger: Ledger, written: Ledger, paths: Collection[str], mode: WriteMode, reason: str | None
) -> Ledger:
    """Return the rows of the paths from a write of rows_of_paths(), and each other row of the ledger (the paths).

    A write of the mode lower with a reason gives each row of the paths that reason, and its value does not change.
    No path gives the written ledger itself.  Complexity: linear in the rows.

    Args:
        ledger: The ledger before the write
        written: The ledger that the write gave from rows_of_paths(ledger, paths)
        paths: The paths of the write
        mode: The mode of the write
        reason: The reason of the write, or None
    """
    if not paths:
        return written
    kept = {key: entry for key, entry in ledger.base.items() if key.path not in paths}
    own = written.base
    if reason and mode == WriteMode.LOWER:
        own = {key: replace(entry, reason=reason) for key, entry in own.items()}
    return replace(written, base={**kept, **own})


def key_text(key: Key) -> str:
    """Return the path, the kind and the entity of a key as the cells of its row give them: "PATH | KIND | ENTITY"."""
    cells = (head_of_path(key.path), key.kind or rows_grammar.EMPTY_CELL, key.entity or rows_grammar.EMPTY_CELL)
    return rows_grammar.SEPARATOR.join(cells)


def named_keys(ledger: Ledger, item: str, kind: str) -> list[Key]:
    """Return the sorted keys of the rows that an item names, of the kind `kind`, or of each kind for "".

    The reason of a row gives the forms of an item.  An empty item names no row.  Complexity: linear in the rows.
    """
    path, separator, entity = item.partition(rows_grammar.SEPARATOR)
    if separator:
        wanted = (path_of_head(path), "" if entity == rows_grammar.EMPTY_CELL else entity)
        found = [key for key in ledger.base if (key.path, key.entity) == wanted]
    else:
        found = [key for key in ledger.base if item and item in (key.path, key.entity)]
    return sorted(key for key in found if not kind or key.kind == kind)


def reasoned(ledger: Ledger, request: RowReason) -> Ledger:
    """Return the ledger with the reason of the request in the one row that each item names (the reason of a row).

    Raises:
        LedgerError: If the request gives no reason, or an item names no row or more than one row of the kind of the
            request

    Complexity: linear in the rows times the items.
    """
    if not request.reason:
        raise LedgerError("a write of the reason of a row gives the reason with --reason TEXT")
    of_kind = f" of the kind {request.kind}" if request.kind else ""
    named: set[Key] = set()
    for item in request.items:
        keys = named_keys(ledger, item, request.kind)
        if not keys:
            raise LedgerError(
                f"the ledger of {ledger.rule} has no row{of_kind} that '{item}' names.  Give the path, the entity, or "
                f"'PATH | ENTITY' of the row as the ledger holds them"
            )
        if len(keys) > 1:
            shown = "; ".join(key_text(key) for key in keys)
            raise LedgerError(
                f"'{item}' names {len(keys)} rows{of_kind} of the ledger of {ledger.rule}, and a write of a reason "
                f"changes one row for each item: {shown}.  Give 'PATH | ENTITY' of one row, and --kind KIND when two "
                f"rows of different kinds have that path and that entity"
            )
        named.add(keys[0])
    base = {key: replace(entry, reason=request.reason) if key in named else entry for key, entry in ledger.base.items()}
    return replace(ledger, base=base)


def needed_reasons(ledger: Ledger) -> Ledger:
    """Return the ledger with no reason row that holds no count row (the reason of a prefix)."""
    idle = ledger.idle_reasons()
    return replace(ledger, reasons=tuple(item for item in ledger.reasons if item not in idle)) if idle else ledger


@dataclass(frozen=True, slots=True)
class Merged:
    """The result of merge(): the text of the ledger, or None for no file, and each key whose counts merge by a sum."""

    text: str | None
    summed: tuple[Key, ...]


def three_way[Item](base: Item, ours: Item, theirs: Item, what: str) -> Item:
    """Return the side that changed an item, or the item that the two sides agree on (the merge).

    Raises:
        LedgerError: If the two sides change the item differently
    """
    if theirs == base or ours == theirs:
        return ours
    if ours == base:
        return theirs
    raise LedgerError(f"the two sides change {what} differently")


type RowSides = tuple[Entry | None, Entry | None, Entry | None]


def row_counts(entries: RowSides) -> tuple[int, int, int] | None:
    """Return the base, ours and theirs counts of a row, with 0 for a side with no row, or None for a value admit."""
    counts = [0 if item is None else item.value for item in entries]
    if not all(isinstance(count, int) for count in counts):
        return None
    base_count, ours_count, theirs_count = (int(count) for count in counts)
    return base_count, ours_count, theirs_count


def joined_reason(first: str, second: str) -> str:
    """Return two reasons as one text: the first, then the second.  A reason that is empty gives no part."""
    if not first or not second:
        return first or second
    return f"{first.rstrip('.')}.  {second}"


def merged_reason(ours: str, theirs: str) -> str:
    """Return the reason of a summed count row whose reasons the two sides change differently (the merge).

    The two reasons join in their sorted order, so the merge does not depend on which side is ours.
    """
    first, second = sorted((ours, theirs))
    return joined_reason(first, second)


def summed_entry(key: Key, entries: RowSides, where: str, equal: EqualChange) -> Entry | None:
    """Return the row of two changes of one count: ours plus theirs less the base, or None for 0 or less (the merge).

    A side with no row has the count 0.  In the mode SUM, two reasons that the two sides change differently join.

    Raises:
        LedgerError: If a side has the value admit, or the two sides change the reason differently in the mode AGREE
    """
    counts = row_counts(entries)
    if counts is None:
        raise LedgerError(f"the two sides change {where} differently")
    base_count, ours_count, theirs_count = counts
    base_reason, ours_reason, theirs_reason = ("" if item is None else item.reason for item in entries)
    try:
        reason = three_way(base_reason, ours_reason, theirs_reason, f"the reason of {where}")
    except LedgerError:
        if equal != EqualChange.SUM:
            raise
        reason = merged_reason(ours_reason, theirs_reason)
    count = ours_count + theirs_count - base_count
    return Entry(key, count, reason) if count > 0 else None


def is_equal_count_change(entries: RowSides) -> bool:
    """Tell if the two sides change the count of a row from the base to one value (EqualChange of the merge)."""
    counts = row_counts(entries)
    return counts is not None and counts[1] == counts[2] != counts[0]


def largest_entry(key: Key, entries: RowSides, where: str) -> Entry:
    """Return the row of the larger value of two changes of one row of a max ledger (the merge).

    Each side keeps a row with a value at or above the value of the base, and one side or the two raise the value.  On
    equal values, ours gives the row.

    Raises:
        LedgerError: If a side removes the row, keeps a value below the value of the base, or no side raises the value,
            so the two sides change only the reason, in different ways
    """
    base, ours, theirs = entries
    if ours is None or theirs is None:
        raise LedgerError(f"one side removes {where}, and the other side changes it")
    if base is not None:
        floor = float(base.value)
        if min(float(ours.value), float(theirs.value)) < floor:
            raise LedgerError(
                f"one side lowers {where} below its value {value_text(base.value)} in the base, and the other side "
                f"changes it.  A write of the policy max lowers no value"
            )
        if max(float(ours.value), float(theirs.value)) <= floor:
            raise LedgerError(f"the two sides change the reason of {where} differently, and no side raises its value")
    chosen = theirs if float(theirs.value) > float(ours.value) else ours
    return Entry(key, chosen.value, chosen.reason)


def merged_entry(rule: Rule, key: Key, entries: RowSides, equal: EqualChange) -> tuple[Entry | None, bool]:
    """Return the merged row of one key from its base, ours and theirs rows, and tell if two counts merged by a sum.

    The row is None for no row (the merge).

    Raises:
        LedgerError: If the two sides change the row differently, and the merge gives no row of the two changes
    """
    base, ours, theirs = (None if item is None else (item.value, item.reason) for item in entries)
    where = f"the row {described(key)} of {key.path or '-'}"
    if equal == EqualChange.SUM and rule.policy == Policy.COUNT and is_equal_count_change(entries):
        return summed_entry(key, entries, where, equal), True
    try:
        cells = three_way(base, ours, theirs, where)
    except LedgerError:
        if rule.policy == Policy.COUNT:
            return summed_entry(key, entries, where, equal), True
        if rule.policy == Policy.MAX:
            return largest_entry(key, entries, where), False
        raise
    return (None if cells is None else Entry(key, cells[0], cells[1])), False


def merge(
    rule: Rule,
    texts: tuple[str | None, str | None, str | None],
    shown: str,
    equal: EqualChange = EqualChange.AGREE,
) -> Merged:
    """Return the ledger of two changes of one base: the base, ours and theirs texts (the merge).

    A text of None is a ledger with no file.  `equal` tells how two sides that change one count to one value merge.

    Raises:
        LedgerError: If a text does not read, ours or theirs is not in the form of render(), or the two sides conflict

    Complexity: O(r log r) for r rows of the three ledgers.
    """
    try:
        ledgers = [empty(rule) if text is None else parse(text, shown, rule.id, rule.policy) for text in texts]
    except rows_grammar.RowsError as problem:
        raise LedgerError(f"{shown} does not read: {problem}") from None
    base, ours, theirs = ledgers
    if texts[1] is not None and render(ours) != texts[1]:
        raise LedgerError(f"{shown} of the main branch is not in the form that the writer of the ledger gives")
    if texts[2] is not None and render(theirs) != texts[2]:
        raise LedgerError(f"{shown} of the change is not in the form that the writer of the ledger gives")
    comment = three_way(base.comment, ours.comment, theirs.comment, f"the head comment of {shown}")
    reasons: list[PrefixReason] = []
    base_reasons, ours_reasons, theirs_reasons = (
        {item.prefix: item.reason for item in ledger.reasons} for ledger in ledgers
    )
    for prefix in sorted({*base_reasons, *ours_reasons, *theirs_reasons}):
        reason = three_way(
            base_reasons.get(prefix),
            ours_reasons.get(prefix),
            theirs_reasons.get(prefix),
            f"the reason row of {prefix} in {shown}",
        )
        if reason is not None:
            reasons.append(PrefixReason(prefix, reason))
    rows: dict[Key, Entry] = {}
    summed: list[Key] = []
    for key in sorted(set(base.base) | set(ours.base) | set(theirs.base)):
        row_sides = (base.base.get(key), ours.base.get(key), theirs.base.get(key))
        entry, is_summed = merged_entry(rule, key, row_sides, equal)
        if is_summed:
            summed.append(key)
        if entry is not None:
            rows[key] = entry
    result = needed_reasons(Ledger(rule.id, rule.policy, comment, rows, tuple(reasons)))
    return Merged(render(result) if result.base else None, tuple(summed))
