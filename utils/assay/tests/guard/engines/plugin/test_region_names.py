"""The test of the named kinds of an opt-out region in the rule quarantine (assay.guard.engines.plugin.quarantine).

`guard selftest tests.guard.engines.plugin.test_region_names` runs the test.
Each case plants the finding lines and the region lines of a build, or the rows
of a ledger, in a throwaway directory.  Exit 0 when each case holds, else 1.
"""

import tempfile
from collections.abc import Mapping, Sequence
from pathlib import Path

from assay.core import kinds, testing
from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core.paths import REPO_ROOT
from assay.guard import counts_file
from assay.guard.engines.plugin import quarantine, runner
from assay.loop import gate
from assay.readers import sections

RULE = quarantine.RULE
OPTED_OUT = quarantine.OPTED_OUT
REGION = quarantine.REGION
LEDGER_HEAD = "# A planted ledger.\nformat 1\nrule quarantine\n"
DIRECTORY = "test/"
SPENT = "PROBE[spent-handle]"
NAMED = f"{SPENT}(moved-use)"


def key(kind: str, entity: str) -> rule_ledger.Key:
    """Return the key of a row of the planted directory."""
    return rule_ledger.Key(DIRECTORY, kind, entity)


def planted_ledger(rows: str) -> rule_ledger.Ledger:
    """Return the ledger of the rule with the planted rows."""
    with tempfile.TemporaryDirectory(prefix="region-names-") as work:
        root = Path(work)
        path = rule_ledger.ledger_path(RULE, root)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(LEDGER_HEAD + rows, encoding="utf-8")
        return rule_ledger.read(rule_ledger.rule_of(RULE), root)


def messages(counts: Mapping[rule_ledger.Key, int], rows: str) -> list[str]:
    """Return the messages of the verdict of the counts of a build against the planted rows."""
    return [item.message for item in quarantine.evaluate(counts, planted_ledger(rows), None, "build")]


def key_cases(expect: testing.Expect) -> None:
    """Check the key of the row of an opted-out line, and the parts of the key of a region."""
    two = "PROBE[spent-handle](moved-use, two-names)"
    expect("the base of a key has no names", quarantine.base_key(two) == SPENT and quarantine.base_key(SPENT) == SPENT)
    expect(
        "the names of a key are its kinds, and a key with no parentheses has none",
        quarantine.names_in(two) == ("moved-use", "two-names") and quarantine.names_in(SPENT) == (),
    )
    expect(
        "a finding of a named kind has the row of its kind",
        quarantine.cover_key(two, "two-names left and right") == "PROBE[spent-handle](two-names)",
    )
    expect(
        "a finding of a raw kind has the row of the region with no names",
        quarantine.cover_key(two, "raw-pointer-object int*") == SPENT,
    )
    lines = [
        sections.Finding("test/a.cpp", 7, 3, RULE, OPTED_OUT, "moved-use handle after a move of handle"),
        sections.Finding("test/a.cpp", 8, 3, RULE, OPTED_OUT, "raw-pointer-object int*"),
    ]
    reasons, problems = quarantine.reasons_of(lines, {"test/a.cpp": ((5, NAMED),)})
    expect(
        "two findings of one region have two rows, one for the named kind and one for the raw kinds",
        [reasons[line] for line in lines] == [NAMED, SPENT] and not problems,
    )
    doubled = quarantine.duplicate_keys({"test/a.cpp": ((5, NAMED),), "test/b.cpp": ((9, SPENT),)})
    expect("two regions with one tag are an error, also when only one of them has names", len(doubled) == 1)
    expect(
        "each kind of a borrow, a move, a linear value, a brand and shared state is covered by name",
        {"stale-borrow", "moved-use", "static-linear", "arena-member", "thread-bound-static", "forged-tag"}
        <= kinds.tree_table().named_kinds(),
    )
    covers = {row.text: row.cover for row in kinds.tree_table().kinds}
    expect(
        "a cast into an enumeration and a contract are covered by name, and a fast-math option by no region",
        {"enum-cast", "contract-specifier", "contract-semantic"} <= kinds.tree_table().named_kinds()
        and covers["fast-math-override"] == "never",
    )
    expect(
        "a raw type and a raw call are no named kind",
        kinds.tree_table().named_kinds().isdisjoint({"std-entity", "raw-pointer-object", "c-library-call"}),
    )


def verdict_cases(expect: testing.Expect) -> None:
    """Check the verdict of a name: with a finding, with none, and with a finding of a different configuration only."""
    rows = f"test/ | region | 1 | {NAMED} | -\ntest/ | opted-out | 2 | {NAMED} | -\n"
    region = {key(REGION, NAMED): 1}
    used = {**region, key(OPTED_OUT, NAMED): 2}
    expect("a name with its findings at their row passes", messages(used, rows) == [])
    expect("a name passes in a build with no finding, when the ledger holds its row", messages(region, rows) == [])
    found = messages(region, f"test/ | region | 1 | {NAMED} | -\n")
    expect(
        "a name with no finding in the build and no row in the ledger is an error",
        len(found) == 1 and "names the kind moved-use, and it covers no finding of the kind" in found[0],
    )
    unread = messages({}, f"test/ | region | 1 | {NAMED} | -\n")
    expect("a build that does not compile the region judges no name", unread == [])
    two = "PROBE[spent-handle](moved-use, two-names)"
    held = f"test/ | region | 1 | {two} | -\ntest/ | opted-out | 2 | {NAMED} | -\n"
    traded = {key(REGION, two): 1, key(OPTED_OUT, NAMED): 1, key(OPTED_OUT, "PROBE[spent-handle](two-names)"): 1}
    expect(
        "a finding of a different named kind at the same count is an error",
        any(
            f"1 findings of the kind two-names in the opt-out region {SPENT}, and the ledger admits 0" in text
            for text in messages(traded, held)
        ),
    )
    raw = {key(REGION, NAMED): 1, key(OPTED_OUT, NAMED): 2, key(OPTED_OUT, SPENT): 1}
    expect(
        "a raw finding in the region does not use the row of the named kind",
        any(
            f"1 findings in the opt-out region {SPENT}, and the ledger admits 0" in text for text in messages(raw, rows)
        ),
    )


def write_cases(expect: testing.Expect) -> None:
    """Check the error of the ledger that a write stored."""
    region = f"test/ | region | 1 | {NAMED} | -\n"
    expect(
        "a ledger with a name and no row of its findings has an error",
        "test/ PROBE[spent-handle](moved-use): moved-use" in quarantine.unused_rows(planted_ledger(region)),
    )
    expect(
        "a ledger with a row for each name has none",
        quarantine.unused_rows(planted_ledger(region + f"test/ | opted-out | 1 | {NAMED} | -\n")) == "",
    )
    expect(
        "a region with no name needs no row of a named kind",
        quarantine.unused_rows(planted_ledger(f"test/ | region | 1 | {SPENT} | -\n")) == "",
    )


def reduced(rows: str, builds: Mapping[str, Mapping[rule_ledger.Key, int]]) -> tuple[int, str, str]:
    """Run the write of a reduce over the counts files of the builds on a planted ledger.

    A counts file stands for a build of the round, or for the kept counts of a configuration that the round did not
    build.  Returns the status, the printed text and the rows of the ledger after the write.
    """
    with tempfile.TemporaryDirectory(prefix="region-names-") as work:
        root = Path(work)
        path = rule_ledger.ledger_path(RULE, root)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(LEDGER_HEAD + rows, encoding="utf-8")
        registry = [
            line
            for line in (REPO_ROOT / rule_registry.REGISTRY_PATH).read_text(encoding="utf-8").splitlines()
            if line.startswith(f"rule {RULE} ")
        ]
        (root / rule_registry.REGISTRY_PATH).write_text(rule_registry.planted(registry), encoding="utf-8")
        files = []
        for name, counts in builds.items():
            files.append(root / f"{name}.json")
            counts_file.written(files[-1], counts_file.StoredCounts(RULE, name, dict(counts)))
        request = runner.WriteRequest(root, None, stored=tuple(files))
        status, printed = testing.captured(lambda: quarantine.write(rule_ledger.rule_of(RULE), request))
        text = path.read_text(encoding="utf-8")
    return status, printed, "\n".join(line for line in text.splitlines() if line.startswith("test/"))


def reduce_cases(expect: testing.Expect) -> None:
    """Check the reduce of a round: a dead name, and a finding of a configuration that the round did not build."""
    raw = rule_ledger.Key("test/b/", "raw-pointer-object", "")
    rows = (
        f"test/ | opted-out | 1 | {NAMED} | -\n"
        f"test/ | region | 1 | {NAMED} | -\n"
        "test/b/ | raw-pointer-object | 3 | - | -\n"
    )
    corrected = {key(REGION, NAMED): 1, raw: 1}
    status, printed, after = reduced(rows, {"default": corrected, "tsan": corrected})
    expect(
        f"a reduce with a dead name lowers each row, and then it exits with an error that names the region: {printed}",
        status == 1
        and "test/b/ | raw-pointer-object | 1 | - | -" in after
        and "opted-out" not in after
        and "test/ PROBE[spent-handle](moved-use): moved-use" in printed,
    )
    used = {**corrected, key(OPTED_OUT, NAMED): 1}
    status, printed, after = reduced(rows, {"default": corrected, "kept-bench-fuzz": used})
    expect(
        "a finding that stands only in the kept counts of bench-fuzz, which the round did not build, keeps its row and "
        f"its name, and each other row falls: {after}",
        status == 0
        and f"test/ | opted-out | 1 | {NAMED} | -" in after
        and "test/b/ | raw-pointer-object | 1 | - | -" in after,
    )
    built = [item.name for item in gate.CONFIGURATIONS if item.name != "bench-fuzz"]
    with tempfile.TemporaryDirectory(prefix="region-names-") as work:
        root = Path(work)
        words, reason = gate.kept_reduce_words(root, root, root, RULE, built, "HEAD")
    expect(
        f"a round with no build and no kept counts of bench-fuzz gets no reduce, so no row falls: {reason}",
        words == [] and "did not build bench-fuzz" in reason,
    )


def main(argv: Sequence[str]) -> int:
    """Run the test and return its exit code."""
    return testing.run(__name__.removeprefix("assay."), argv, (key_cases, verdict_cases, write_cases, reduce_cases))
