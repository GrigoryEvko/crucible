"""The test of the judge of a measured value against a rule of the policy max (assay.core.budget).

`guard selftest tests.core.test_budget` runs the test.  Each case judges one
value against a planted limit and planted rows.  Exit 0 when each case
holds, else 1.  The cases of a ledger read the registry of the tree: the rule
static-tls has one limit, and the rules step-cost and step-memory have one
limit for each kind of step.  The write of step-memory gives a new row the
configuration of its build.
"""

import os
import tempfile
from dataclasses import replace
from pathlib import Path

from assay.core import budget as cost_budget
from assay.core import cache, cache_root, testing
from assay.core import ledger as rule_ledger
from assay.core import meter as cost_meter
from assay.core import registry as rule_registry
from assay.core import report as check_report

BUDGET = check_report.Budget("step-memory", 4.0, "GB", "a planted quantity", "compile")
UNSETTLED_NS = 3_600_000_000_000
# A rule of the tree with one limit, and a rule of the tree with one limit for each kind, with the form of their items.
SCALAR_RULE = "static-tls"
SCALAR_FORMS = {"": cost_meter.ITEM_OUTPUT}
KEYED_RULE = "step-cost"
KEYED_FORMS = {"compile": cost_meter.ITEM_FILE, "fixture": cost_meter.ITEM_FILE}
# The rule of the tree whose write gives a new row the configuration of its build, the form of the item of two of its
# kinds, and two configurations of a build (the configuration of a row of assay.core.meter).
MEMORY_RULE = cost_budget.STEP_MEMORY
MEMORY_FORMS = {"compile": cost_meter.ITEM_OUTPUT, "test": cost_meter.ITEM_NAME}
CONFIGURATION = "x86_64-debug-analyzer-v3"
OTHER_CONFIGURATION = "x86_64-debug-asan-v3"
MEMORY_HEAD = f"# a planted ledger\nformat 1\nrule {MEMORY_RULE}\n"


def rows_of(admitted: dict[str, float], kind: str = "compile") -> cost_budget.Rows:
    """Return planted rows of one kind, each with its value, at the lines that start at line 3."""
    return cost_budget.Rows(
        "utils/ledgers/step-memory.txt",
        {
            (kind, item): cost_budget.Admission(line, value, "a planted reason")
            for line, (item, value) in enumerate(admitted.items(), start=3)
        },
    )


def level_of(found: check_report.Finding | None) -> str:
    """Return the level of a finding, or "none"."""
    return "none" if found is None else found.level


def analyzer_cases(expect: testing.Expect) -> None:
    """Give the limits of a build with the analyzer and of each other build (the step rules)."""
    limits = {"compile": 3.5, "analyzer": 7.0, "link": 1.0}
    expect(
        "a compile of an analyzer build has the limit of the kind analyzer",
        cost_budget.limits_of_build(limits, True) == {"compile": 7.0, "link": 1.0},
    )
    expect(
        "a compile of each other build has its own limit, and no judge reads the kind analyzer",
        cost_budget.limits_of_build(limits, False) == {"compile": 3.5, "link": 1.0},
    )
    expect(
        "a rule with no limit of the kind analyzer keeps its limits",
        cost_budget.limits_of_build({"compile": 4.0}, True) == {"compile": 4.0},
    )


def verdict_cases(expect: testing.Expect) -> None:
    """Give the verdict of one value against the limit and a row (the verdict)."""
    cases: dict[tuple[float, float | None], str] = {
        (2.0, None): cost_budget.NO_FINDING,
        (4.0, None): cost_budget.NO_FINDING,
        (4.5, None): cost_budget.ERROR,
        (4.5, 5.0): cost_budget.ADMITTED,
        (5.5, 5.0): cost_budget.ADMITTED,
        (5.6, 5.0): cost_budget.RISEN,
        (3.0, 5.0): cost_budget.NO_FINDING,
        (4.0, 5.0): cost_budget.NO_FINDING,
    }
    for (value, kept), wanted in cases.items():
        expect(
            f"the value {value} with the kept value {kept} and a noise of 10 % gives the verdict {wanted or 'none'}",
            cost_budget.verdict(value, 4.0, kept, 0.1) == wanted,
        )
    expect(
        "a value equal to the kept value with its noise is not more than it",
        cost_budget.verdict(4.4, 4.0, 4.0, 0.1) == cost_budget.ADMITTED,
    )
    expect(
        "a row gives no finding for a value at or below the limit, also when the value halves, because a ledger "
        "fails only on a growth",
        cost_budget.verdict(4.0, 4.0, 6.0, 1.0) == cost_budget.NO_FINDING
        and cost_budget.verdict(2.5, 4.0, 6.0, 1.0) == cost_budget.NO_FINDING,
    )
    expect(
        "the noise of a time, a memory, an instruction count and the machine code of an object is that of NOISE, and "
        "a byte count has none",
        [cost_budget.noise_of(unit) for unit in ("s", "GB", "G", "KB", "bytes")] == [1.0, 0.1, 0.08, 0.08, 0.0],
    )
    sized = check_report.Budget("object-size", 1024.0, "KB", "a planted quantity", "object")
    size_rows = cost_budget.Rows(
        "utils/ledgers/object-size.txt", {("object", "unit.o"): cost_budget.Admission(3, 1100.0, "r")}
    )
    shared, grown_object = (
        cost_budget.judge("object-size", sized, cost_budget.Measure("unit.o", "u", value, "said", "object"), size_rows)
        for value in (1187.9, 1188.3)
    )
    expect(
        "a row of the unit KB keeps its object up to the margin of 8 % of the shared headers: a growth of 7.99 % "
        "gives no finding, and a growth of 8.03 % is an error",
        level_of(shared) == "none" and level_of(grown_object) == "error",
    )
    with tempfile.TemporaryDirectory(prefix="test-budget-noise-") as scratch:
        table = Path(scratch) / "registry.txt"
        table.write_text(
            rule_registry.planted(
                [rule_registry.measured_rule("planted-cost", {"compile": 110, "test": 500}, "G", "a count")]
            ),
            encoding="utf-8",
        )
        counted = check_report.budget_of(rule_registry.load(table, str(table)).rules["planted-cost"], "compile")
    count_rows = cost_budget.Rows(
        "utils/ledgers/planted-cost.txt", {("compile", "u"): cost_budget.Admission(3, 165.712, "r")}
    )
    grown, drifted = (
        cost_budget.judge("planted-cost", counted, cost_budget.Measure("u", "u", value, "said", "compile"), count_rows)
        for value in (178.9, 179.1)
    )
    expect(
        "the limit of a kind with the unit G has the noise of an instruction count.  A count 7.96 % over its row "
        "gives no finding, and a count 8.08 % over it is an error",
        counted.unit == cost_budget.UNIT_TEXTS["G"]
        and counted.limit == 110.0
        and cost_budget.noise_of(counted.unit) == cost_budget.NOISE["G"]
        and level_of(grown) == "none"
        and level_of(drifted) == "error",
    )
    expect(
        "check_report.classify() agrees with verdict() for each value with no row",
        [check_report.classify(value, BUDGET) for value in (2.0, 4.0, 4.5)] == [None, None, "error"],
    )


# The rows that a correct change crossed on 2026-11-21 and then raised, from the history of the ledgers: the rule, its
# unit, the item, the kept value of the row and the measured value of the raise.  The last row is the cost of a door
# that a cut lowered later.  The margin of 8 % keeps it too, because a refusal on a budget row finds no defect.
CROSSINGS_2026_11_21: tuple[tuple[str, str, str, float, float, bool], ...] = (
    ("step-cost", "G", "layer_sentinel_foundation Scan.cpp.o", 120.284, 123.912, True),
    ("object-size", "KB", "test_vigil_divergence.cpp.o", 770.189, 795.114, True),
    ("object-size", "KB", "parallel_pointwise_unit_double.cpp.o", 790.274, 806.396, True),
    ("object-size", "KB", "test_vigil.cpp.o", 833.269, 864.401, True),
    ("object-size", "KB", "test_bench_harness.cpp.o", 1169.705, 1206.571, True),
    ("object-size", "KB", "test_trace_loader.cpp.o", 793.791, 852.123, True),
)


def crossing_cases(expect: testing.Expect) -> None:
    """Replay the crossed rows of 2026-11-21 against the margins of NOISE (the noise)."""
    for rule_id, unit, item, kept, measured, is_kept in CROSSINGS_2026_11_21:
        found = cost_budget.verdict(measured, 0.0, kept, cost_budget.noise_of(unit))
        wanted = cost_budget.ADMITTED if is_kept else cost_budget.RISEN
        rise = measured / kept - 1.0
        expect(
            f"the row of {item} of {rule_id} at {kept:g} {unit} {'keeps' if is_kept else 'does not keep'} the measure "
            f"{measured:g} {unit} of 2026-11-21, {rise:.2%} over the row, with the margin "
            f"{cost_budget.noise_of(unit):.0%} of the unit {unit}",
            found == wanted,
        )
    kept_count = sum(
        1
        for _, unit, _, kept, measured, _ in CROSSINGS_2026_11_21
        if cost_budget.verdict(measured, 0.0, kept, cost_budget.noise_of(unit)) == cost_budget.ADMITTED
    )
    expect(
        "the margins keep each of the 6 rows that a correct change crossed on 2026-11-21, where 2 % kept none",
        kept_count == len(CROSSINGS_2026_11_21)
        and not any(measured <= kept * 1.02 for _, _, _, kept, measured, _ in CROSSINGS_2026_11_21),
    )


def row_cases(expect: testing.Expect) -> None:
    """Give the row of one kind and item, the shown ledger and the first problem of the ledger (the rows)."""
    with tempfile.TemporaryDirectory(prefix="test-budget-") as scratch:
        ledger = str(Path(scratch) / f"{SCALAR_RULE}.txt")
        found, _, problem = cost_budget.row_of(SCALAR_RULE, "", cost_meter.ITEM_OUTPUT, ledger, "unit.o")
        expect("a ledger that is not there gives no row and no problem", found is None and not problem)
        cost_meter.write_ledger_rows(
            SCALAR_RULE, SCALAR_FORMS, ledger, {("", "unit.o"): (5.0, "a planted reason")}, "# a planted ledger\n"
        )
        expect(
            "write_ledger_rows() gives each row of a rule with one limit an empty KIND cell",
            "@build/unit.o | - | 5 | - | a planted reason" in Path(ledger).read_text(encoding="utf-8"),
        )
        found, shown, problem = cost_budget.row_of(SCALAR_RULE, "", cost_meter.ITEM_OUTPUT, ledger, "unit.o")
        expect(
            "row_of() gives the row of the item, and the ledger as a message shows it",
            found is not None
            and (found.value, found.reason) == (5.0, "a planted reason")
            and shown.endswith(f"{SCALAR_RULE}.txt")
            and not problem,
        )
        other, _, _ = cost_budget.row_of(SCALAR_RULE, "", cost_meter.ITEM_OUTPUT, ledger, "other.o")
        expect("row_of() gives no row of a different item", other is None)
        with open(ledger, "a", encoding="utf-8") as handle:
            handle.write("- | - | 1.0 | - | a row with no item\n")
        _, _, problem = cost_budget.row_of(SCALAR_RULE, "", cost_meter.ITEM_OUTPUT, ledger, "unit.o")
        expect("row_of() gives the first problem of the ledger with its line", problem.split(":")[0].isdigit())
        keyed = str(Path(scratch) / f"{KEYED_RULE}.txt")
        cost_meter.write_ledger_rows(
            KEYED_RULE,
            KEYED_FORMS,
            keyed,
            {("compile", "src/A.cpp"): (7.0, "the compile row"), ("fixture", "src/A.cpp"): (8.0, "a second")},
            "# a planted ledger\n",
        )
        text = Path(keyed).read_text(encoding="utf-8")
        first, _, first_problem = cost_budget.row_of(KEYED_RULE, "compile", cost_meter.ITEM_FILE, keyed, "src/A.cpp")
        second, _, _ = cost_budget.row_of(KEYED_RULE, "fixture", cost_meter.ITEM_FILE, keyed, "src/A.cpp")
        missing, _, _ = cost_budget.row_of(KEYED_RULE, "test", cost_meter.ITEM_FILE, keyed, "src/A.cpp")
        expect(
            "write_ledger_rows() gives the KIND cell of each row its kind, and row_of() gives the row of the kind of "
            "the call.  Two kinds of the same item have two rows",
            "src/A.cpp | compile | 7 | - | the compile row" in text
            and first is not None
            and first.value == 7.0
            and not first_problem
            and second is not None
            and second.value == 8.0
            and missing is None,
        )


def configuration_cases(expect: testing.Expect) -> None:
    """Read the row of the configuration of a build first, and the row of each build when it has none (the rows)."""
    with tempfile.TemporaryDirectory(prefix="test-budget-") as scratch:
        ledger = Path(scratch) / f"{MEMORY_RULE}.txt"
        ledger.write_text(
            f"{MEMORY_HEAD}"
            f"@{CONFIGURATION}/keyed.o | compile | 7 | - | the row of one configuration\n"
            "@build/both.o | compile | 5 | - | the row of each build\n"
            f"@{CONFIGURATION}/both.o | compile | 8 | - | the row of one configuration for the same item\n"
            f"@{CONFIGURATION} | test | 2 | test_keyed | the row of a test of one configuration\n",
            encoding="utf-8",
        )
        own = cost_budget.read_rows(MEMORY_RULE, MEMORY_FORMS, ledger, CONFIGURATION)
        other = cost_budget.read_rows(MEMORY_RULE, MEMORY_FORMS, ledger, OTHER_CONFIGURATION)
        unnamed = cost_budget.read_rows(MEMORY_RULE, MEMORY_FORMS, ledger)
        keyed = ("compile", "keyed.o")
        expect(
            "a row of one configuration keeps its item in a build of that configuration, and in no other build",
            keyed in own.admitted
            and own.admitted[keyed].value == 7.0
            and keyed not in other.admitted
            and keyed not in unnamed.admitted
            and not own.problems
            and not other.problems,
        )
        both = ("compile", "both.o")
        expect(
            "the row of the configuration of the build takes the place of the row of each build for the same item, "
            "and each other build reads the row of each build",
            own.admitted[both].value == 8.0
            and other.admitted[both].value == 5.0
            and unnamed.admitted[both].value == 5.0,
        )
        test = ("test", "test_keyed")
        expect(
            "a row of a name with the PATH @CONFIGURATION keeps the test in that configuration only",
            test in own.admitted and test not in other.admitted and test not in unnamed.admitted,
        )
        found, _, problem = cost_budget.row_of(
            MEMORY_RULE, "compile", cost_meter.ITEM_OUTPUT, str(ledger), "keyed.o", CONFIGURATION
        )
        missing, _, _ = cost_budget.row_of(
            MEMORY_RULE, "compile", cost_meter.ITEM_OUTPUT, str(ledger), "keyed.o", OTHER_CONFIGURATION
        )
        expect(
            "row_of() gives the row of the configuration of the call, and no row in a different configuration",
            found is not None and found.value == 7.0 and not problem and missing is None,
        )
        ledger.write_text(
            f"{MEMORY_HEAD}"
            "@/empty.o | compile | 5 | - | a row with no configuration\n"
            f"@{CONFIGURATION} | compile | 5 | - | a row of an output with no output\n"
            f"@{CONFIGURATION}/entity.o | compile | 5 | test_x | a row of an output with an entity\n"
            "@a:b/colon.o | compile | 5 | - | a configuration with a character that no name holds\n"
            "@build | test | 2 | test_build | the word build names no configuration\n",
            encoding="utf-8",
        )
        refused = cost_budget.read_rows(MEMORY_RULE, MEMORY_FORMS, ledger, CONFIGURATION)
        expect(
            "a row with no configuration, an output row with no output or with an entity, a configuration with a "
            "character that no name holds, and the word build as a configuration are each an error at its line that "
            "names the form of a row of one configuration, and they keep nothing",
            not refused.admitted
            and [problem.line for problem in refused.problems] == [4, 5, 6, 7, 8]
            and "@CONFIGURATION/OUTPUT for one configuration" in refused.problems[0].message
            and "@CONFIGURATION for one configuration" in refused.problems[4].message,
        )
        expect(
            "item_cells() gives the cells of a row of one configuration, and a file has no configuration",
            cost_meter.item_cells("x.o", cost_meter.ITEM_OUTPUT, CONFIGURATION) == (f"@{CONFIGURATION}/x.o", "")
            and cost_meter.item_cells("test_x", cost_meter.ITEM_NAME, CONFIGURATION) == (f"@{CONFIGURATION}", "test_x")
            and cost_meter.item_cells("src/A.cpp", cost_meter.ITEM_FILE, CONFIGURATION) == ("src/A.cpp", ""),
        )


def judge_cases(expect: testing.Expect) -> None:
    """Judge one value against the limit of its kind and the rows (the judge)."""
    empty = rows_of({})
    measure = cost_budget.Measure("unit.o", "@build/unit.o", 5.0, "the compile took 5.00 GB", "compile")
    with check_report.github_actions(False):
        small = (cost_budget.Measure("u", "u", value, "said", "compile") for value in (4.0, 3.0))
        expect(
            "a value at the limit gives no finding, and a value below it gives none",
            all(cost_budget.judge("step-memory", BUDGET, item, empty) is None for item in small),
        )
        found = cost_budget.judge("step-memory", BUDGET, measure, empty)
        expect(
            "a value above the limit with no row gives an error at the item, which names the kind of its limit",
            found is not None
            and found.level == "error"
            and found.path == "@build/unit.o"
            and "above the limit of the kind compile 4 GB" in found.message,
        )
        admitted = cost_budget.judge("step-memory", BUDGET, measure, rows_of({"unit.o": 5.2}))
        expect("a row of the kind and the item above the limit keeps it, and gives no finding", admitted is None)
        other_kind = cost_budget.judge("step-memory", BUDGET, measure, rows_of({"unit.o": 5.2}, "link"))
        expect("a row of a different kind of the same item keeps nothing", level_of(other_kind) == "error")
        noisy = cost_budget.judge(
            "step-memory",
            BUDGET,
            cost_budget.Measure("unit.o", "u", 5.7, "s", "compile"),
            rows_of({"unit.o": 5.2}),
        )
        expect("a row keeps its item up to the kept value with the noise of its unit", noisy is None)
        spare = cost_budget.judge(
            "step-memory",
            BUDGET,
            cost_budget.Measure("unit.o", "@build/unit.o", 1.5, "s", "compile"),
            rows_of({"unit.o": 5.2}),
        )
        expect(
            "a row of an item at or under the limit gives no finding, because a ledger fails only on a growth",
            spare is None,
        )
        risen = cost_budget.judge(
            "step-memory",
            BUDGET,
            cost_budget.Measure("unit.o", "u", 6.0, "s", "compile"),
            rows_of({"unit.o": 5.2}),
        )
        expect(
            "a value over the kept value with its noise is an error that names the row",
            risen is not None
            and risen.level == "error"
            and "more than the row" in risen.message
            and "step-memory.txt:3" in risen.message,
        )
        scalar = check_report.Budget(SCALAR_RULE, 4.0, "bytes", "a planted quantity")
        plain = cost_budget.judge(SCALAR_RULE, scalar, cost_budget.Measure("u", "u", 5.0, "said"), rows_of({}, ""))
        expect(
            "the error of a rule with one limit names no kind",
            plain is not None and "above the limit 4 bytes" in plain.message,
        )
    with check_report.github_actions(True):
        sized = cost_budget.judge("step-memory", BUDGET, measure, empty)
        expect("on a GitHub runner an error of a memory rule stays an error", level_of(sized) == "error")


def rows_cases(expect: testing.Expect) -> None:
    """Read the rows of a ledger, and refuse a row of a kind that the rule does not have (the rows)."""
    with tempfile.TemporaryDirectory(prefix="test-budget-") as scratch:
        ledger = Path(scratch) / f"{SCALAR_RULE}.txt"
        rows = cost_budget.read_rows(SCALAR_RULE, cost_meter.ITEM_OUTPUT, ledger)
        expect("a ledger that does not exist has no row and no problem", not rows.admitted and not rows.problems)
        cost_meter.write_ledger_rows(
            SCALAR_RULE,
            SCALAR_FORMS,
            str(ledger),
            {("", "unit.o"): (5.0, "a planted reason"), ("", "base.o"): (4.5, "a second row")},
            "# a planted ledger\n",
        )
        rows = cost_budget.read_rows(SCALAR_RULE, cost_meter.ITEM_OUTPUT, ledger)
        expect(
            "read_rows() gives the row of each item with the kind ''",
            set(rows.admitted) == {("", "unit.o"), ("", "base.o")}
            and rows.admitted[("", "unit.o")].value == 5.0
            and not rows.problems,
        )
        ledger.write_text(
            f"# a planted ledger\nformat 1\nrule {SCALAR_RULE}\n@build/unit.o | x86_64-debug-asan | 5 | - | a kind\n",
            encoding="utf-8",
        )
        kinded = cost_budget.read_rows(SCALAR_RULE, cost_meter.ITEM_OUTPUT, ledger)
        expect(
            "a row with a KIND of a rule with one limit is an error at its line, and it keeps nothing",
            not kinded.admitted
            and [problem.line for problem in kinded.problems] == [4]
            and "@build/OUTPUT | - | VALUE | - | REASON" in kinded.problems[0].message,
        )
        keyed = Path(scratch) / f"{KEYED_RULE}.txt"
        keyed.write_text(
            f"# a planted ledger\nformat 1\nrule {KEYED_RULE}\n"
            "src/A.cpp | compile | 7 | - | a compile row\n"
            "src/B.cpp | test | 4 | - | a row of a kind that the judge does not read\n"
            "src/C.cpp | other | 7 | - | a row of a kind that the rule does not have\n"
            "@build/src/D.cpp | fixture | 7 | - | a row of the wrong form\n",
            encoding="utf-8",
        )
        read = cost_budget.read_rows(KEYED_RULE, KEYED_FORMS, keyed)
        expect(
            "read_rows() of a rule with kinds gives the rows of the kinds of the call, skips a row of a different "
            "kind of the rule, and gives an error for a row of a kind that the rule does not have and for a row of "
            "the wrong form",
            set(read.admitted) == {("compile", "src/A.cpp")}
            and [problem.line for problem in read.problems] == [6, 7]
            and "the kind of a row of the rule step-cost is one of" in read.problems[0].message
            and "FILE | fixture | VALUE | - | REASON" in read.problems[1].message,
        )


def write_cases(expect: testing.Expect) -> None:
    """Write a row only for an item above the limit that no row keeps, and remove and lower no row (the write)."""
    scalar = check_report.Budget(SCALAR_RULE, 4.0, "GB", "a planted quantity")
    kept_key = rule_ledger.Key("@build/kept.o", "", "")
    gone_key = rule_ledger.Key("@build/gone.o", "", "")
    ledger = replace(
        rule_ledger.empty(rule_ledger.rule_of(SCALAR_RULE)),
        base={
            kept_key: rule_ledger.Entry(kept_key, 6.0, "a kept row"),
            gone_key: rule_ledger.Entry(gone_key, 7.0, "an item that this build does not hold"),
        },
    )
    measures = [
        ("small.o", 1.0, scalar),
        ("kept.o", 5.0, scalar),
        ("noisy.o", 4.0, scalar),
    ]
    written = cost_budget.raised_ledger(ledger, cost_meter.ITEM_OUTPUT, measures, None)
    expect(
        "a write with no item that needs a row and no reason keeps each row, also the row of an item that the build "
        "does not hold, and lowers no kept value",
        written.base == ledger.base,
    )
    try:
        cost_budget.raised_ledger(ledger, cost_meter.ITEM_OUTPUT, [("new.o", 5.0, scalar)], None)
        refused = False
    except rule_ledger.LedgerError as problem:
        refused = "--reason" in str(problem)
    expect("a new row with no reason is refused, and the message names --reason", refused)
    try:
        cost_budget.raised_ledger(ledger, cost_meter.ITEM_OUTPUT, [("kept.o", 7.0, scalar)], None)
        risen_refused = False
    except rule_ledger.LedgerError:
        risen_refused = True
    expect("a higher kept value with no reason is refused", risen_refused)
    raised = cost_budget.raised_ledger(
        ledger, cost_meter.ITEM_OUTPUT, [("kept.o", 7.0, scalar), ("new.o", 5.0001, scalar)], "a planted reason"
    )
    new_key = rule_ledger.Key("@build/new.o", "", "")
    expect(
        "a write with a reason gives a new row and a higher kept value the reason, rounds the value up, and keeps "
        "each other row",
        raised.base[kept_key].value == 7.0
        and raised.base[kept_key].reason == "a planted reason"
        and raised.base[new_key].value == 5.001
        and raised.base[gone_key] == ledger.base[gone_key],
    )
    lower = cost_budget.raised_ledger(ledger, cost_meter.ITEM_OUTPUT, [("kept.o", 4.5, scalar)], "a reason")
    expect("a measure under the kept value lowers no row", lower.base[kept_key].value == 6.0)
    compiled = check_report.Budget(KEYED_RULE, 140.0, "G", "a planted quantity", "compile")
    keyed = cost_budget.raised_ledger(
        rule_ledger.empty(rule_ledger.rule_of(KEYED_RULE)), KEYED_FORMS, [("src/A.cpp", 150.0, compiled)], "a reason"
    )
    expect(
        "a write gives the row the kind of the limit of its measure",
        set(keyed.base) == {rule_ledger.Key("src/A.cpp", "compile", "")},
    )


def keyed_write_cases(expect: testing.Expect) -> None:
    """Give a new row of step-memory the configuration of its build, and raise a row in its own form (the write)."""
    compiled = check_report.Budget(MEMORY_RULE, 4.0, "GB", "a planted quantity", "compile")
    tested = check_report.Budget(MEMORY_RULE, 1.5, "GB", "a planted quantity", "test")
    empty = rule_ledger.empty(rule_ledger.rule_of(MEMORY_RULE))
    written = cost_budget.raised_ledger(empty, MEMORY_FORMS, [("new.o", 5.0, compiled)], "a reason", CONFIGURATION)
    expect(
        "a new row of step-memory gets the configuration of the build",
        set(written.base) == {rule_ledger.Key(f"@{CONFIGURATION}/new.o", "compile", "")},
    )
    unnamed = cost_budget.raised_ledger(empty, MEMORY_FORMS, [("new.o", 5.0, compiled)], "a reason")
    expect(
        "a build with no configuration writes a row of each build",
        set(unnamed.base) == {rule_ledger.Key("@build/new.o", "compile", "")},
    )
    named = cost_budget.raised_ledger(empty, MEMORY_FORMS, [("test_x", 2.0, tested)], "a reason", CONFIGURATION)
    expect(
        "a new row of a test gets the PATH @CONFIGURATION",
        set(named.base) == {rule_ledger.Key(f"@{CONFIGURATION}", "test", "test_x")},
    )
    each_key = rule_ledger.Key("@build/each.o", "compile", "")
    own_key = rule_ledger.Key(f"@{CONFIGURATION}/own.o", "compile", "")
    ledger = replace(
        empty,
        base={
            each_key: rule_ledger.Entry(each_key, 5.0, "a kept row of each build"),
            own_key: rule_ledger.Entry(own_key, 5.0, "a kept row of one configuration"),
        },
    )
    raised = cost_budget.raised_ledger(
        ledger, MEMORY_FORMS, [("each.o", 6.0, compiled), ("own.o", 6.0, compiled)], "a reason", CONFIGURATION
    )
    expect(
        "a risen row keeps its form: the row of each build stays a row of each build, and the row of the "
        "configuration rises in place",
        set(raised.base) == {each_key, own_key}
        and raised.base[each_key].value == 6.0
        and raised.base[own_key].value == 6.0,
    )
    other = cost_budget.raised_ledger(ledger, MEMORY_FORMS, [("own.o", 6.0, compiled)], "a reason", OTHER_CONFIGURATION)
    expect(
        "a row of a different configuration keeps nothing of the build, so the item gets a new row of the "
        "configuration of the build, and the other row stays",
        rule_ledger.Key(f"@{OTHER_CONFIGURATION}/own.o", "compile", "") in other.base
        and other.base[own_key].value == 5.0,
    )
    admitted_key = rule_ledger.Key("@build/admitted.o", "compile", "")
    unnamed_key = rule_ledger.Key("@build/unnamed.o", "compile", "")
    admitting = replace(
        empty,
        base={
            admitted_key: rule_ledger.Entry(admitted_key, 6.0, "a row of each build"),
            unnamed_key: rule_ledger.Entry(unnamed_key, 6.0, "a row of each build"),
        },
    )
    measured = [("admitted.o", 5.0, compiled), ("unnamed.o", 5.0, compiled)]
    copied = cost_budget.raised_ledger(admitting, MEMORY_FORMS, measured, "a reason", CONFIGURATION, {"admitted.o"})
    copy_key = rule_ledger.Key(f"@{CONFIGURATION}/admitted.o", "compile", "")
    expect(
        "the copy: a named item above the limit that only a row of each build keeps gets a row of the configuration "
        "of the build with its own measure, the row of each build stays, and an unnamed item of the same write gets "
        "no row",
        set(copied.base) == {admitted_key, unnamed_key, copy_key}
        and copied.base[copy_key].value == 5.0
        and copied.base[admitted_key] == admitting.base[admitted_key],
    )
    unreasoned = cost_budget.raised_ledger(admitting, MEMORY_FORMS, measured, None, CONFIGURATION, {"admitted.o"})
    expect("a write with no reason copies no row, and changes no row", unreasoned.base == admitting.base)
    costed = check_report.Budget(KEYED_RULE, 140.0, "G", "a planted quantity", "compile")
    plain = cost_budget.raised_ledger(
        rule_ledger.empty(rule_ledger.rule_of(KEYED_RULE)),
        {"compile": cost_meter.ITEM_OUTPUT},
        [("x.o", 150.0, costed)],
        "a reason",
        CONFIGURATION,
    )
    expect(
        "a new row of a rule that KEYED_RULES does not hold judges each build",
        set(plain.base) == {rule_ledger.Key("@build/x.o", "compile", "")},
    )


def memo_cases(expect: testing.Expect) -> None:
    """Hold the cache of the rows of a ledger (the memo of the rows of assay.core.meter)."""
    rule, forms = SCALAR_RULE, SCALAR_FORMS
    with tempfile.TemporaryDirectory(prefix="test-budget-") as scratch:
        ledger = str(Path(scratch) / f"{SCALAR_RULE}.txt")
        cost_meter.write_ledger_rows(rule, forms, ledger, {("", "unit.o"): (5.0, "a planted reason")}, "# planted\n")
        with cache.scratch_root():
            memo = cost_meter.rows_memo(rule, forms, ledger, UNSETTLED_NS)
            first, _, _ = cost_meter.read_ledger_rows(rule, forms, ledger, UNSETTLED_NS)
            expect(
                "a ledger that changed in the settle period gives its rows, and no entry.  The case gives a settle "
                "period of an hour, so that the load of the host cannot settle the ledger before the read",
                memo is not None
                and not memo[1]
                and first == {("", "unit.o"): (4, 5.0, "a planted reason")}
                and not os.path.exists(memo[0]),
            )
            settled = testing.wait_until(lambda: (cost_meter.rows_memo(rule, forms, ledger) or ("", False))[1], 2.0)
            entry, _ = cost_meter.rows_memo(rule, forms, ledger) or ("", False)
            cost_meter.read_ledger_rows(rule, forms, ledger)
            expect("a settled ledger gets an entry of its rows", settled and os.path.isfile(entry))
            rows_cache = cache.cache_root(cost_meter.ROWS_CACHE)
            expect(
                "the entry is in the cache that loop test holds in its limit",
                rows_cache is not None and Path(entry).is_relative_to(rows_cache),
            )
            other_forms = cost_meter.rows_memo(rule, {"": cost_meter.ITEM_NAME}, ledger)
            expect(
                "the forms of the kinds of the call are a part of the key of an entry",
                other_forms is not None and other_forms[0] != entry,
            )
            configured = cost_meter.rows_memo(rule, forms, ledger, configuration=CONFIGURATION)
            other_configured = cost_meter.rows_memo(rule, forms, ledger, configuration=OTHER_CONFIGURATION)
            expect(
                "the configuration of the judged build is a part of the key of an entry, so two configurations read "
                "one ledger into two entries",
                configured is not None
                and other_configured is not None
                and len({entry, configured[0], other_configured[0]}) == 3,
            )
            lined = {("", "first.o"): (4, 1.0, "the first line"), ("", "second.o"): (5, 2.0, "the second line")}
            cost_meter.write_rows_memo(
                entry, {("", "second.o"): lined[("", "second.o")], ("", "first.o"): lined[("", "first.o")]}, []
            )
            kept = cost_meter.read_rows_memo(entry)
            expect(
                "an entry keeps the rows in the sequence of their lines, as the parse gives them, with the kind of "
                "each row",
                kept is not None and list(kept[0]) == [("", "first.o"), ("", "second.o")],
            )
            cost_meter.write_rows_memo(entry, {("", "unit.o"): (3, 9.0, "the planted entry")}, [])
            held, _, _ = cost_meter.read_ledger_rows(rule, forms, ledger)
            expect("a read takes the rows of the entry with no parse", held[("", "unit.o")][1] == 9.0)
            cost_meter.write_ledger_rows(rule, forms, ledger, {("", "unit.o"): (6.0, "a new reason")}, "# planted\n")
            fresh, _, _ = cost_meter.read_ledger_rows(rule, forms, ledger)
            expect("a changed ledger gets a new key, and its rows", fresh[("", "unit.o")][1:] == (6.0, "a new reason"))
        with testing.environment_variable(cache_root.ROOT_VARIABLE, cache_root.OFF):
            expect("with the caches off, no entry", cost_meter.rows_memo(rule, forms, ledger) is None)


def scope_cases(expect: testing.Expect) -> None:
    """Tell which outputs of a build the measured rules judge (the scope)."""
    cases = {
        "bench/CMakeFiles/bench_x.dir/bench_x.cpp.o": False,
        "bench/bench_x": False,
        "test/CMakeFiles/test_x.dir/test_x.cpp.o": True,
        "benchmarks/x.o": True,
        "test/bench/x.o": True,
        "/elsewhere/bench/x.o": True,
        "../bench/x.o": True,
    }
    for output, wanted in cases.items():
        expect(f"is_judged({output!r}) is {wanted}", cost_budget.is_judged(output) is wanted)


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (
            analyzer_cases,
            verdict_cases,
            crossing_cases,
            row_cases,
            configuration_cases,
            judge_cases,
            rows_cases,
            write_cases,
            keyed_write_cases,
            memo_cases,
            scope_cases,
        ),
    )
