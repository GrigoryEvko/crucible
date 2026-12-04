"""The test of the rule view-escape (assay.guard.engines.plugin.view_escape).

`guard selftest tests.guard.engines.plugin.test_view_escape` runs the test.
Each case gives the module a planted census with the finding lines of the
plugin.  Each kind that the row of the rule in the registry names gives one
error with its message, and the message holds the entity of the line.  Exit 0
when each case holds, else 1.
"""

from pathlib import Path

from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core import testing
from assay.guard.engines.plugin import runner, view_escape
from assay.readers import sections

RULE = view_escape.RULE
PATH = "src/planted.cpp"
ENTITY = "planted::reader"


def judged(found: list[sections.Finding]) -> list[check_report.Finding]:
    """Return the findings of the module for a planted census of the lines FOUND."""
    return view_escape.findings(runner.PluginContext(Path("."), None, runner.Census(1, frozenset(found))))


def kind_cases(expect: testing.Expect) -> None:
    """Check that each kind of the rule gives one error that holds the entity, and that each message names a kind."""
    kinds = rule_registry.load().rules[RULE].kinds
    for number, kind in enumerate(kinds, start=1):
        try:
            found = judged([sections.Finding(PATH, number, 1, RULE, kind, ENTITY)])
            texts = [item.message for item in found]
        except (KeyError, IndexError, ValueError) as failure:
            texts = [f"{type(failure).__name__}: {failure}"]
        expect(
            f"a line of the kind {kind} gives one error that holds the entity of the line",
            len(texts) == 1 and f"({ENTITY})" in texts[0],
        )
    expect(
        "each message of the module names a kind of the row of the rule in the registry",
        set(view_escape.MESSAGES) <= set(kinds),
    )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (kind_cases,))
