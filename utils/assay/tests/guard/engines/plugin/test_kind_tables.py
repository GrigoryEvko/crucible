"""The test of the kind tables of the engine plugin against utils/tools/quarantine/kinds.def.

`guard selftest tests.guard.engines.plugin.test_kind_tables` runs the test.
Each case writes one line.  Exit 0 when each case holds, else 1.

Cases
    Each module of assay.guard.engines.plugin with the text of a rule of
    kinds.def in RULE holds its kind tables against the rows of that rule
    (assay.core.kinds):
      * each key of a table ACTIONS, MESSAGES, DANGER or GRANT_MESSAGES is a
        kind of the rule, so a renamed or a moved kind leaves no stale text
      * a table ACTIONS or MESSAGES gives the message of each kind of the rule
        that is a finding, so a new kind gets its message with its row.  The
        tables DANGER and GRANT_MESSAGES hold a part of the kinds, and the
        module gives the others in its own branches
    The error tables of the witness hold the start of the error of each kind
    of the mode each_mode of their rules, and no other key.  The values of
    the enumeration Kind of the rule home are the kinds of its rows.  An
    import of each module names each of its kinds through the reader, so a
    stale text stops the import.
"""

import importlib
import pkgutil
from collections.abc import Mapping

from assay.core import kinds, testing
from assay.guard.engines import plugin as plugin_engine
from assay.guard.engines.plugin import home, witness

# The tables of a module that give a message for a kind, and the tables of them that give one for each finding kind.
TABLES = ("ACTIONS", "MESSAGES", "DANGER", "GRANT_MESSAGES")
FULL_TABLES = frozenset({"ACTIONS", "MESSAGES"})
# The modes of a kind whose line is a finding.
FINDING_MODES = (kinds.BY_RULE, kinds.BY_INCLUDE, kinds.EACH_MODE)
# The error tables of the witness, each with its rule.
WITNESS_TABLES = (
    ("ESCAPE_ERRORS", witness.ESCAPE_RULE),
    ("SPECIALIZATION_ERRORS", witness.SPECIALIZATION_RULE),
    ("BASE_NAMESPACE_ERRORS", witness.BASE_NAMESPACE_RULE),
    ("SCOPE_ERRORS", witness.BRAND_ESCAPE_RULE),
    ("SUM_ERRORS", witness.MUST_CONSUME_RULE),
    ("STATIC_ERRORS", witness.PROCESS_WIDE_RULE),
    ("FRESH_ERRORS", witness.FRESH_BRAND_RULE),
)


def module_tables() -> list[tuple[str, str, str, Mapping[str, str]]]:
    """Return the module, its rule, the name and the content of each kind table of each module of the engine."""
    table = kinds.tree_table()
    rules = {row.text for row in table.rules}
    found: list[tuple[str, str, str, Mapping[str, str]]] = []
    for module_info in pkgutil.iter_modules(plugin_engine.__path__):
        module = importlib.import_module(f"{plugin_engine.__name__}.{module_info.name}")
        rule = getattr(module, "RULE", None)
        if not isinstance(rule, str) or rule not in rules:
            continue
        for name in TABLES:
            content = getattr(module, name, None)
            if isinstance(content, dict):
                found.append((module_info.name, rule, name, content))
    return found


def module_cases(expect: testing.Expect) -> None:
    """Check each kind table of each module of the engine against the rows of its rule."""
    table = kinds.tree_table()
    tables = module_tables()
    expect("the modules of the engine hold kind tables", len(tables) > 20)
    for module_name, rule, name, content in tables:
        stale = sorted(key for key in content if key not in table.kinds_of(rule))
        expect(f"each key of {module_name}.{name} is a kind of the rule {rule}: {stale}", not stale)
        if name in FULL_TABLES:
            missing = sorted(kind for kind in table.kinds_of(rule, FINDING_MODES) if kind not in content)
            expect(f"{module_name}.{name} gives the message of each finding kind of {rule}: {missing}", not missing)


def witness_cases(expect: testing.Expect) -> None:
    """Check each error table of the witness against the kinds of the mode each_mode of its rule."""
    table = kinds.tree_table()
    for name, rule in WITNESS_TABLES:
        content: Mapping[str, str] = getattr(witness, name)
        each_mode = table.kinds_of(rule, (kinds.EACH_MODE,))
        expect(
            f"witness.{name} gives the start of the error of each kind of {rule} that is an error in each mode",
            sorted(content) == sorted(each_mode),
        )


def home_cases(expect: testing.Expect) -> None:
    """Check the enumeration Kind of the rule home against the rows of the rule."""
    expect(
        "the values of home.Kind are the kinds of the rule home in kinds.def",
        sorted(kind.value for kind in home.Kind) == sorted(kinds.tree_table().kinds_of(home.RULE)),
    )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (module_cases, witness_cases, home_cases))
