"""The test of the admit of the rows of opt-out regions (assay.guard.admit).

`guard selftest tests.guard.test_admit` runs the test.  Each case writes one
line.  Exit 0 when each case holds, else 1.

The cases plant a tree with the rule quarantine of the registry of this tree
and a ledger, and give the counts of a build under the paths.  The admit
must write only the rows of the kinds region and opted-out under the paths
that rise or are new, also the row of a kind that a region covers only by
name, keep each other row, refuse a short reason, a rise of a different kind
and an entity that is no key of a region, and print one line of the diff for
each written row.
"""

import tempfile
from pathlib import Path

from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core import testing
from assay.core.paths import REPO_ROOT
from assay.guard import admit

REASON = "libbpf takes the raw descriptor of the perf event and closes it at the end"
ENTITY = "ABI[perf-event-attach]"
HEAD = "format 1\nrule quarantine\n"
LEDGER = (
    f"{HEAD}"
    f"src/other/ | opted-out | 1 | MEASURE[clock-read] | -\n"
    f"src/perf/ | opted-out | 3 | {ENTITY} | the first reason\n"
    "src/perf/ | std-object | 2 | - | -\n"
)


def planted_tree(work: Path) -> Path:
    """Plant a tree with the rule quarantine of this tree and the planted ledger, and return it."""
    rows = [
        line
        for line in (REPO_ROOT / rule_registry.REGISTRY_PATH).read_text(encoding="utf-8").splitlines()
        if line.startswith("rule quarantine ")
    ]
    root = work / "tree"
    (root / "utils" / "ledgers").mkdir(parents=True)
    (root / rule_registry.REGISTRY_PATH).write_text(rule_registry.planted(rows), encoding="utf-8")
    (root / rule_ledger.shown_path(admit.RULE_ID)).write_text(LEDGER, encoding="utf-8")
    return root


def key(path: str, kind: str, entity: str = "") -> rule_ledger.Key:
    """Return the key of a row of the ledger of the rule quarantine."""
    return rule_ledger.Key(path, kind, entity)


def ledger_text(root: Path) -> str:
    """Return the text of the planted ledger."""
    return (root / rule_ledger.shown_path(admit.RULE_ID)).read_text(encoding="utf-8")


def admit_cases(expect: testing.Expect) -> None:
    """Hold the write: the rows under the path that rise or are new, the other rows, and the diff."""
    with tempfile.TemporaryDirectory(prefix="guard-admit-") as work_text:
        root = planted_tree(Path(work_text))
        region = "ABI[program-by-name]"
        counts = {
            key("src/perf/", "opted-out", ENTITY): 4,
            key("src/perf/", "region", region): 1,
            key("src/perf/", "std-object"): 2,
            key("src/other/", "opted-out", "MEASURE[clock-read]"): 5,
        }
        lines = admit.admit(root, root / "build", (), ("src/perf/",), REASON, lambda: counts)
        text = ledger_text(root)
        expect(
            f"the admit writes the rise and the new row under the path, keeps the old reason, joins the new one, and "
            f"leaves the row of a different path: {lines}",
            lines
            == [
                f"~ src/perf/ | opted-out | 3 -> 4 | {ENTITY} | the first reason.  {REASON}",
                f"+ src/perf/ | region | 1 | {region} | {REASON}",
            ]
            and "src/other/ | opted-out | 1 | MEASURE[clock-read] | -" in text
            and "src/perf/ | std-object | 2 | - | -" in text,
        )
        lines = admit.admit(root, root / "build", (), ("src/perf/",), REASON, lambda: counts)
        expect("a second admit of the same counts writes nothing", lines == [])
        named = {
            key("src/perf/", "opted-out", f"{ENTITY}(stale-borrow)"): 2,
            key("src/perf/", "region", f"{ENTITY}(moved-use, stale-borrow)"): 1,
        }
        lines = admit.admit(root, root / "build", (), ("src/perf/",), REASON, lambda: named)
        expect(
            f"the admit writes the row of a named kind and the row of a region that names two kinds: {lines}",
            lines
            == [
                f"+ src/perf/ | opted-out | 2 | {ENTITY}(stale-borrow) | {REASON}",
                f"+ src/perf/ | region | 1 | {ENTITY}(moved-use, stale-borrow) | {REASON}",
            ]
            and f"src/perf/ | opted-out | 2 | {ENTITY}(stale-borrow) | {REASON}" in ledger_text(root),
        )


def refusal_cases(expect: testing.Expect) -> None:
    """Hold the refusals: a short reason, a rise of a different kind, and an entity that is no key of a region."""
    refusals = {
        "a reason of fewer than 8 words": ("too short a reason", {key("src/perf/", "opted-out", ENTITY): 4}),
        "a rise of a kind outside an opted-out region": (REASON, {key("src/perf/", "std-object"): 3}),
        "a region whose entity has no class": (REASON, {key("src/perf/", "region", "a region with no class"): 1}),
        "a region whose entity is the old form with no tag": (REASON, {key("src/perf/", "region", "ABI: a reason"): 1}),
        "a region whose tag has an uppercase letter": (REASON, {key("src/perf/", "region", "ABI[Perf-Attach]"): 1}),
        "a name that is a raw kind": (REASON, {key("src/perf/", "opted-out", f"{ENTITY}(std-object)"): 1}),
        "an opted-out row with two kinds": (
            REASON,
            {key("src/perf/", "opted-out", f"{ENTITY}(moved-use, stale-borrow)"): 1},
        ),
        "names in a wrong order": (REASON, {key("src/perf/", "region", f"{ENTITY}(two-names, moved-use)"): 1}),
        "empty parentheses": (REASON, {key("src/perf/", "region", f"{ENTITY}()"): 1}),
    }
    for label, (reason, counts) in refusals.items():
        with tempfile.TemporaryDirectory(prefix="guard-admit-refusal-") as work_text:
            root = planted_tree(Path(work_text))

            def planted_counts(
                counts: dict[rule_ledger.Key, int] = counts,
            ) -> dict[rule_ledger.Key, int]:
                """Return the planted counts of the case."""
                return counts

            try:
                admit.admit(root, root / "build", (), ("src/perf/",), reason, planted_counts)
                problem = ""
            except admit.AdmitError as error:
                problem = str(error)
            expect(
                f"the admit refuses {label} and writes nothing: {problem}",
                bool(problem) and ledger_text(root) == LEDGER,
            )
    expect(
        "a reason of 8 words passes the length check, and one of 7 does not",
        admit.reason_problem("one two three four five six seven eight") == ""
        and admit.reason_problem("one two three four five six seven") != "",
    )


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (admit_cases, refusal_cases))
