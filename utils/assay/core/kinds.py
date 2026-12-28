"""The rules and the kinds of the quarantine plugin (utils/tools/quarantine/kinds.def), for the readers of Python.

The file
    plugin.h of the quarantine plugin includes kinds.def, and the
    preprocessor reads each row as a macro call.  This module reads the same
    file with a strict grammar, so the two readings give the same rows:

        file  = { line "\\n" }
        line  = "" | comment | rule | kind
        comment = "//" { each character except "\\n" }
        rule  = 'CRUCIBLE_RULE(' ENUMERATOR ', "' TEXT '", ' WAY ', ' LINES ')'
        kind  = 'CRUCIBLE_KIND(' ENUMERATOR ', "' TEXT '", ' RULE ', ' MODE ', ' KEY ', ' LEDGER ', ' OWNER ', '
                COVER ')'

    The head comment of kinds.def gives the meaning of each column.  The
    reader refuses each other line with its number: a row on two lines, a
    block comment, a directive or a space at the end of a line.  So no row
    that the preprocessor hides or joins can make the two readings differ.
    The reader also refuses a value that no column takes, a kind of a rule
    with no rule row, and a second row with the enumerator or the text of a
    row of its sort.  plugin.h refuses each of them at compile time too.

The plugin
    The argument kinds of the plugin writes kinds.txt, one row `kind RULE
    KIND` for each kind that is no join_record, and then the kinds opted-out
    and region of the rule quarantine (write_kinds of plugin.cpp).
    plugin_rows() gives the same rows, and plugin_differences() compares them
    with the kinds.txt of a build.

Usage
    from assay.core import kinds
    kinds.tree_table().counted_line_rules()
    guard selftest tests.core.test_kinds

Complexity: linear in the lines of the file, and a second call of tree_table() reads no file.
"""

import functools
import re
from collections.abc import Iterable
from dataclasses import dataclass
from pathlib import Path

from assay.core import rows as rows_grammar

# The file of the tree, beside the sources of the plugin.
KINDS_DEF = Path(__file__).resolve().parents[2] / "tools" / "quarantine" / "kinds.def"
COMMENT_PREFIX = "//"
RULE_ROW = re.compile(r'CRUCIBLE_RULE\(([a-z][a-z0-9_]*), "([a-z][a-z0-9-]*)", ([a-z_]+), ([a-z_]+)\)')
KIND_ROW = re.compile(
    r'CRUCIBLE_KIND\(([a-z][a-z0-9_]*), "([a-z][a-z0-9-]*)", ([a-z][a-z0-9_]*), ([a-z_]+), ([a-z_]+), ([a-z_]+), '
    r"([a-z_]+), ([a-z_]+)\)"
)
# The values of each column, as the enumerations of plugin.h spell them.
FAMILY = "family"
COUNTED = "counted"
WAYS = (FAMILY, "plain")
LINES = (COUNTED, "uncounted")
BY_RULE = "by_rule"
BY_INCLUDE = "by_include"
EACH_MODE = "each_mode"
RECORD = "record"
JOIN_RECORD = "join_record"
MODES = (BY_RULE, BY_INCLUDE, EACH_MODE, RECORD, JOIN_RECORD)
KEYS = ("place", "entity")
FILE_LEDGER = "file"
LEDGERS = ("directory", FILE_LEDGER)
NO_OWNER = "no_owner"
OWNER_NAMES = "owner_names"
OWNERS = (NO_OWNER, "owner_calls", OWNER_NAMES)
BY_NAME = "by_name"
COVERS = ("by_region", BY_NAME, "never")
# The modes of a kind whose line is no finding.
RECORD_MODES = frozenset((RECORD, JOIN_RECORD))
# The two kinds of the report of the rule quarantine that are no rows of the file (kOptedOutKind and kRegionKind of
# plugin.h), and the rule of the two.
REPORT_RULE = "quarantine"
REPORT_KINDS = ("opted-out", "region")
# The word of a row of kinds.txt.
PLUGIN_ROW_WORD = "kind"


class KindsError(ValueError):
    """The file of the kinds does not obey its grammar, or a reader asks for a rule or a kind that it does not hold."""


@dataclass(frozen=True, slots=True)
class RuleRow:
    """One rule row: the enumerator of the rule, its text, its way, its lines and the line of the row."""

    enumerator: str
    text: str
    way: str
    lines: str
    line: int

    @property
    def is_family(self) -> bool:
        """True for a family rule: its module judges each line against the ledger of the rule."""
        return self.way == FAMILY

    @property
    def is_counted(self) -> bool:
        """True when a line of the rule is a counted line."""
        return self.lines == COUNTED


@dataclass(frozen=True, slots=True)
class KindRow:
    """One kind row: the enumerator of the kind, its text, the text of its rule, and each other column."""

    enumerator: str
    text: str
    rule: str
    mode: str
    key: str
    ledger: str
    owner: str
    cover: str
    line: int

    @property
    def is_record(self) -> bool:
        """True when a line of the kind is a record and no finding (the modes record and join_record)."""
        return self.mode in RECORD_MODES

    @property
    def is_each_mode(self) -> bool:
        """True when a finding of the kind is an error in each mode."""
        return self.mode == EACH_MODE


@dataclass(frozen=True, slots=True)
class KindTable:
    """The rule rows and the kind rows of one file of the kinds, in the order of the file."""

    rules: tuple[RuleRow, ...]
    kinds: tuple[KindRow, ...]

    def rule(self, text: str) -> RuleRow:
        """Return the row of the rule with the text TEXT.

        Raises:
            KindsError: If no rule row has the text
        """
        for row in self.rules:
            if row.text == text:
                return row
        raise KindsError(f"kinds.def has no rule row with the text {text}")

    def kind_row(self, rule: str, text: str) -> KindRow:
        """Return the row of the kind TEXT of the rule RULE.

        Raises:
            KindsError: If no kind row has the rule and the text
        """
        for row in self.kinds:
            if row.rule == rule and row.text == text:
                return row
        raise KindsError(f"kinds.def has no kind {text} of the rule {rule}: name a kind of a row of the file")

    def kind(self, rule: str, text: str) -> str:
        """Return TEXT when it is a kind of the rule RULE, so a reader of Python names only a kind of the file.

        Raises:
            KindsError: If no kind row has the rule and the text
        """
        return self.kind_row(rule, text).text

    def kinds_of(self, rule: str, modes: Iterable[str] = MODES) -> tuple[str, ...]:
        """Return the text of each kind of the rule RULE with a mode of MODES, in the order of the rows."""
        selected = frozenset(modes)
        return tuple(row.text for row in self.kinds if row.rule == rule and row.mode in selected)

    def rule_of(self, text: str) -> str:
        """Return the rule of the kind with the text TEXT.  Each kind has its own text.

        Raises:
            KindsError: If no kind row has the text
        """
        for row in self.kinds:
            if row.text == text:
                return row.rule
        raise KindsError(f"kinds.def has no kind with the text {text}")

    def counted_line_rules(self) -> tuple[str, ...]:
        """Return the text of each rule whose lines are counted lines, in the order of the rows."""
        return tuple(row.text for row in self.rules if row.is_counted)

    def file_keyed_kinds(self) -> frozenset[str]:
        """Return the text of each kind whose count row keys a line on its file (the ledger file)."""
        return frozenset(row.text for row in self.kinds if row.ledger == FILE_LEDGER)

    def named_kinds(self) -> frozenset[str]:
        """Return the text of each kind that an opt-out region covers only when its text names the kind."""
        return frozenset(row.text for row in self.kinds if row.cover == BY_NAME)

    def owner_kinds(self) -> dict[str, tuple[str, ...]]:
        """Return the kinds that an owner row can name, for each rule with such a kind, in the order of the rows."""
        owners: dict[str, tuple[str, ...]] = {}
        for row in self.kinds:
            if row.owner != NO_OWNER:
                owners[row.rule] = (*owners.get(row.rule, ()), row.text)
        return owners

    def owner_rules_text(self) -> str:
        """Return the rules with an owner kind as one text, such as "owners and syscalls" or "a, b and c".

        The rules come in the order of the first owner kind of each one in the kind rows.  owner_rules_text of
        utils/tools/quarantine/rule_table.cpp gives the same text, and the two readers of the rule table name the
        owner rules with it.
        """
        rules = tuple(self.owner_kinds())
        return f"{', '.join(rules[:-1])} and {rules[-1]}" if len(rules) > 1 else "".join(rules)

    def plugin_rows(self) -> tuple[tuple[str, str], ...]:
        """Return the rows (RULE, KIND) that the argument kinds of the plugin writes, in the order of its file."""
        rows = tuple((row.rule, row.text) for row in self.kinds if row.mode != JOIN_RECORD)
        return (*rows, *((REPORT_RULE, kind) for kind in REPORT_KINDS))


def column_problem(name: str, value: str, values: tuple[str, ...]) -> str:
    """Return the problem of a value that the column NAME does not take, or an empty text."""
    return "" if value in values else f"the column {name} takes {', '.join(values)}, and the row gives {value}"


def parse(text: str, shown: str) -> KindTable:
    """Read the rows of the text of a file of the kinds.  SHOWN names the file in a problem.

    Complexity: linear in the lines of the text.

    Raises:
        KindsError: If the text does not obey the grammar, or a row gives a value, a rule, an enumerator or a text
            that the file refuses
    """
    if not text.endswith("\n"):
        raise KindsError(f"{shown}: the file does not end with a line break")
    rules: list[RuleRow] = []
    kinds: list[tuple[str, str, str, str, str, str, str, str, int]] = []
    for number, line in enumerate(text[:-1].split("\n"), start=1):
        where = f"{shown}:{number}"
        if line == "" or line.startswith(COMMENT_PREFIX):
            continue
        if rule := RULE_ROW.fullmatch(line):
            enumerator, rule_text, way, lines = rule.groups()
            problem = column_problem("WAY", way, WAYS) or column_problem("LINES", lines, LINES)
            if problem:
                raise KindsError(f"{where}: {problem}")
            rules.append(RuleRow(enumerator, rule_text, way, lines, number))
        elif kind := KIND_ROW.fullmatch(line):
            enumerator, kind_text, rule_enumerator, mode, key, ledger, owner, cover = kind.groups()
            problem = (
                column_problem("MODE", mode, MODES)
                or column_problem("KEY", key, KEYS)
                or column_problem("LEDGER", ledger, LEDGERS)
                or column_problem("OWNER", owner, OWNERS)
                or column_problem("COVER", cover, COVERS)
            )
            if problem:
                raise KindsError(f"{where}: {problem}")
            kinds.append((enumerator, kind_text, rule_enumerator, mode, key, ledger, owner, cover, number))
        else:
            raise KindsError(
                f"{where}: the line is no row, no comment and no empty line.  A row stands on one line, with no space "
                f"at its end, and a comment starts with //"
            )
    return KindTable(tuple(rules), resolved_kinds(rules, kinds, shown))


def resolved_kinds(
    rules: list[RuleRow], kinds: list[tuple[str, str, str, str, str, str, str, str, int]], shown: str
) -> tuple[KindRow, ...]:
    """Return the kind rows with the text of their rules, after the checks of the enumerators and the texts.

    Complexity: linear in the rows.

    Raises:
        KindsError: If a kind names a rule with no rule row, or two rows of one sort have one enumerator or one text
    """
    seen: dict[tuple[str, str], int] = {}
    for row in rules:
        for column, value in (("enumerator", row.enumerator), ("text", row.text)):
            if (first := seen.setdefault((f"rule {column}", value), row.line)) != row.line:
                raise KindsError(f"{shown}:{row.line}: the rule row of line {first} has the {column} {value} too")
    texts = {row.enumerator: row.text for row in rules}
    resolved: list[KindRow] = []
    for enumerator, text, rule_enumerator, mode, key, ledger, owner, cover, number in kinds:
        if rule_enumerator not in texts:
            raise KindsError(
                f"{shown}:{number}: the kind row names the rule {rule_enumerator}, and no rule row gives it"
            )
        for column, value in (("enumerator", enumerator), ("text", text)):
            if (first := seen.setdefault((f"kind {column}", value), number)) != number:
                raise KindsError(
                    f"{shown}:{number}: the kind row of line {first} has the {column} {value} too.  The census of a "
                    f"fixture names a kind by its text alone, so each kind has its own text"
                )
        resolved.append(KindRow(enumerator, text, texts[rule_enumerator], mode, key, ledger, owner, cover, number))
    return tuple(resolved)


def load(path: Path = KINDS_DEF) -> KindTable:
    """Read the file of the kinds at PATH.

    Raises:
        KindsError: If the file does not obey its grammar
        OSError: If the file cannot be read
    """
    return parse(path.read_text(encoding="utf-8"), str(path))


@functools.cache
def tree_table() -> KindTable:
    """Return the rows of the file of the kinds of this tree, read one time.

    Raises:
        KindsError: If the file does not obey its grammar
        OSError: If the file cannot be read
    """
    return load()


def plugin_differences(table: KindTable, path: Path) -> list[str]:
    """Return each difference of the rows of the kinds.txt at PATH from the rows of TABLE (plugin_rows()).

    An empty list means that the plugin of the build and this reader read the same rows in the same order.
    Complexity: linear in the rows of the two.

    Raises:
        rows_grammar.RowsError: If the file does not obey the rows grammar
        OSError: If the file cannot be read
    """
    given: list[tuple[str, str]] = []
    problems: list[str] = []
    for row in rows_grammar.read(path):
        if row.words[0] != PLUGIN_ROW_WORD or len(row.words) != 3 or row.cells:
            problems.append(f"{path}:{row.line}: the row is not 'kind RULE KIND'")
            continue
        given.append((row.words[1], row.words[2]))
    wanted = list(table.plugin_rows())
    given_set = frozenset(given)
    wanted_set = frozenset(wanted)
    problems += [
        f"the plugin gives the kind {kind} of the rule {rule}, and kinds.def has no such row"
        for rule, kind in given
        if (rule, kind) not in wanted_set
    ]
    problems += [
        f"kinds.def gives the kind {kind} of the rule {rule}, and the plugin does not give it"
        for rule, kind in wanted
        if (rule, kind) not in given_set
    ]
    if not problems and given != wanted:
        problems.append("the plugin gives the rows of kinds.def in a different order")
    return problems
