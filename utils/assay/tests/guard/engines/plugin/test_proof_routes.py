"""The test of the rule proof-routes (assay.guard.engines.plugin.proof_routes).

`guard selftest tests.guard.engines.plugin.test_proof_routes` runs the test.
Each case gives the module a planted census with the finding lines of the
plugin.  The plugin gives the kind downcast as an error of the compile in each
mode, and the ledger of the rule takes no row of it, so its message offers no
row.  Exit 0 when each case holds, else 1.
"""

from pathlib import Path

from assay.core import report as check_report
from assay.core import testing
from assay.guard.engines.plugin import proof_routes, runner
from assay.readers import sections

RULE = proof_routes.RULE
PATH = "src/planted.cpp"
ENTITY = "downcast: planted::Base -> planted::Derived"


def judged(found: list[sections.Finding]) -> list[check_report.Finding]:
    """Return the findings of the module for a planted census of the lines FOUND."""
    return proof_routes.findings(runner.PluginContext(Path("."), None, runner.Census(1, frozenset(found))))


def downcast_cases(expect: testing.Expect) -> None:
    """Check that a line of the kind downcast gives one error whose message holds the entity and offers no row."""
    found = judged([sections.Finding(PATH, 3, 1, RULE, proof_routes.DOWNCAST, ENTITY)])
    messages = [item.message for item in found]
    expect("a line of the kind downcast gives one error", len(messages) == 1)
    expect("the message of the kind downcast holds the entity", all(ENTITY in message for message in messages))
    expect(
        "the message of the kind downcast offers no row of the ledger, which takes no row of the kind",
        all("row" not in message for message in messages),
    )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (downcast_cases,))
