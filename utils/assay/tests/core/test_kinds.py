"""The test of the reader of the rules and the kinds of the quarantine plugin (assay.core.kinds).

`guard selftest tests.core.test_kinds` runs the test.  Each case writes one
line.  Exit 0 when each case holds, else 1.

Cases
    The reader reads the file kinds.def of the tree and a planted file with
    each sort of row and each column.  It refuses each planted file that
    breaks the grammar, at the line of the problem: a row on two lines, a
    block comment, a directive, a space at the end of a row, a value that no
    column takes, a kind of a rule with no rule row, and a second row with
    the enumerator or the text of a row of its sort.  A kind of two rules
    with one text is refused too, because the census of a fixture names a
    kind by its text alone.
    The rules of the family owner come from the rows: a planted file with
    three rules with an owner kind gives the three, in the order of their
    first owner kind, and the rule table names the rules of the tree with
    the same text when an owner row names no such rule.
    The cross-check compares the rows of the reader with kinds.txt, which
    the argument kinds of the plugin of the build that ASSAY_TEST_BUILD_DIR
    names writes.  The registration of the test in test/CMakeLists.txt gives
    the build directory.  A planted kinds.txt with a missing row, a row of no
    kind and two rows in a different order is the positive control.
"""

import os
import tempfile
from pathlib import Path

from assay.core import kinds, ruletable, testing

BUILD_VARIABLE = "ASSAY_TEST_BUILD_DIR"
KINDS_FILE = Path("quarantine") / "kinds.txt"
PLANTED = (
    "// The planted rules and kinds.\n"
    "\n"
    'CRUCIBLE_RULE(first_rule, "first-rule", plain, uncounted)\n'
    'CRUCIBLE_RULE(second_rule, "second-rule", family, counted)\n'
    "// A kind of the first rule.\n"
    'CRUCIBLE_KIND(plain_kind, "plain-kind", first_rule, by_include, place, directory, no_owner, by_name)\n'
    'CRUCIBLE_KIND(counted_kind, "counted-kind", second_rule, by_rule, entity, file, owner_names, never)\n'
    'CRUCIBLE_KIND(other_kind, "other-kind", second_rule, by_rule, entity, directory, owner_calls, never)\n'
    'CRUCIBLE_KIND(joined_kind, "joined-kind", second_rule, join_record, entity, directory, no_owner, never)\n'
)
# A planted file with three rules with an owner kind.  The first owner kind of the third rule stands first.
OWNERS = (
    'CRUCIBLE_RULE(alpha, "alpha", family, uncounted)\n'
    'CRUCIBLE_RULE(beta, "beta", family, uncounted)\n'
    'CRUCIBLE_RULE(gamma, "gamma", family, uncounted)\n'
    'CRUCIBLE_KIND(gamma_use, "gamma-use", gamma, by_rule, entity, directory, owner_names, never)\n'
    'CRUCIBLE_KIND(alpha_plain, "alpha-plain", alpha, by_rule, entity, directory, no_owner, never)\n'
    'CRUCIBLE_KIND(alpha_use, "alpha-use", alpha, by_rule, entity, directory, owner_calls, never)\n'
    'CRUCIBLE_KIND(beta_use, "beta-use", beta, by_rule, entity, directory, owner_calls, never)\n'
    'CRUCIBLE_KIND(gamma_call, "gamma-call", gamma, by_rule, entity, directory, owner_calls, never)\n'
)
# Each planted change of one line of PLANTED, the line of its problem, and a part of the text of the problem.
REFUSED = (
    (
        "a row on two lines",
        PLANTED.replace("first_rule, by_include,", "first_rule,\n    by_include,"),
        6,
        "no row",
    ),
    ("a block comment", PLANTED.replace("// A kind", "/* A kind */"), 5, "no row"),
    ("a directive", PLANTED.replace("// A kind of the first rule.", "#if 0"), 5, "no row"),
    ("a space at the end of a row", PLANTED.replace("by_name)\n", "by_name) \n", 1), 6, "no space"),
    ("a value that no column takes", PLANTED.replace("by_include", "by_header"), 6, "the column MODE"),
    ("a kind with no cover", PLANTED.replace("no_owner, by_name", "no_owner"), 6, "no row"),
    ("a cover that no region has", PLANTED.replace("by_name", "by_reason"), 6, "the column COVER"),
    (
        "a kind of a rule with no rule row",
        PLANTED.replace("first_rule, by_include", "third_rule, by_include"),
        6,
        "no rule row",
    ),
    ("a second rule row with one enumerator", PLANTED.replace("(second_rule, ", "(first_rule, "), 4, "enumerator"),
    ("a second rule row with one text", PLANTED.replace('"second-rule"', '"first-rule"'), 4, "text"),
    ("a second kind row with one enumerator", PLANTED.replace("(other_kind,", "(counted_kind,"), 8, "enumerator"),
    ("a kind of two rules with one text", PLANTED.replace('"other-kind"', '"plain-kind"'), 8, "census of a fixture"),
    ("a file with no line break at its end", PLANTED.removesuffix("\n"), 0, "line break"),
)


def planted_table() -> kinds.KindTable:
    """Return the table of the planted file."""
    return kinds.parse(PLANTED, "planted.def")


def read_cases(expect: testing.Expect) -> None:
    """Check the rows, the columns and the questions of the planted file and of the file of the tree."""
    table = planted_table()
    expect(
        "a planted file gives its two rule rows and its four kind rows in their order",
        [row.text for row in table.rules] == ["first-rule", "second-rule"]
        and [row.text for row in table.kinds] == ["plain-kind", "counted-kind", "other-kind", "joined-kind"],
    )
    expect("a kind row gives the text of its rule", table.kind_row("first-rule", "plain-kind").rule == "first-rule")
    expect("the counted rules are the rules with the lines counted", table.counted_line_rules() == ("second-rule",))
    expect(
        "the kinds keyed on a file are the kinds with the ledger file",
        table.file_keyed_kinds() == frozenset({"counted-kind"}),
    )
    expect(
        "the named kinds are the kinds that a region covers only by name",
        table.named_kinds() == frozenset({"plain-kind"}),
    )
    expect(
        "the owner kinds of each rule are the kinds with an owner value",
        table.owner_kinds() == {"second-rule": ("counted-kind", "other-kind")},
    )
    expect(
        "the kinds of a mode of a rule come in the order of the rows",
        table.kinds_of("second-rule", (kinds.BY_RULE,)) == ("counted-kind", "other-kind"),
    )
    expect("the rule of a text is the rule of its kind row", table.rule_of("other-kind") == "second-rule")
    expect(
        "the rows of the plugin are each kind that is no join_record and the two kinds of the report",
        table.plugin_rows()
        == (
            ("first-rule", "plain-kind"),
            ("second-rule", "counted-kind"),
            ("second-rule", "other-kind"),
            ("quarantine", "opted-out"),
            ("quarantine", "region"),
        ),
    )
    try:
        table.kind("first-rule", "other-kind")
        refused = False
    except kinds.KindsError:
        refused = True
    expect("a kind of a different rule is refused", refused)
    tree = kinds.tree_table()
    expect(
        "the file of the tree has a rule row for each rule of its kind rows",
        {row.rule for row in tree.kinds} <= {row.text for row in tree.rules},
    )
    expect("a second read of the file of the tree reads no file", kinds.tree_table() is tree)


def owner_cases(expect: testing.Expect) -> None:
    """Check the text of the rules of the family owner, from planted rows and from the rows of the tree."""
    expect(
        "three rules with an owner kind give a text of the three, in the order of their first owner kind",
        kinds.parse(OWNERS, "owners.def").owner_rules_text() == "gamma, alpha and beta",
    )
    expect("one rule with an owner kind gives its text alone", planted_table().owner_rules_text() == "second-rule")
    two_owners = OWNERS.replace(
        "gamma, by_rule, entity, directory, owner_names", "gamma, by_rule, entity, directory, no_owner"
    ).replace("gamma, by_rule, entity, directory, owner_calls", "gamma, by_rule, entity, directory, no_owner")
    expect(
        "two rules with an owner kind give the two, joined with and",
        kinds.parse(two_owners, "owners.def").owner_rules_text() == "alpha and beta",
    )
    try:
        ruletable.parse_owner(["quarantine", "door-use", "planted::name"], "a reason", 1, "planted.txt:1")
        problem = ""
    except ruletable.TableError as failure:
        problem = str(failure)
    expect(
        "an owner row of a rule with no owner kind names the owner rules of the tree in the text of the reader",
        problem.endswith(f"the rules are {kinds.tree_table().owner_rules_text()}")
        and "the rule quarantine is no rule of the family owner" in problem,
    )


def refused_cases(expect: testing.Expect) -> None:
    """Check that each planted change of the grammar or of a column is refused at the line of its problem."""
    for name, text, line, part in REFUSED:
        try:
            kinds.parse(text, "planted.def")
            problem = ""
        except kinds.KindsError as failure:
            problem = str(failure)
        where = f"planted.def:{line}:" if line else "planted.def:"
        expect(f"{name} is refused at its line", problem.startswith(where) and part in problem)


def plugin_cases(expect: testing.Expect) -> None:
    """Check the rows of the reader against kinds.txt of the build, and a planted difference."""
    table = kinds.tree_table()
    with tempfile.TemporaryDirectory(prefix="kinds-") as work:
        rows = [f"kind {rule} {kind}\n" for rule, kind in table.plugin_rows()]
        same = Path(work) / "same.txt"
        same.write_text("# planted\n" + "".join(rows), encoding="utf-8")
        expect(
            "a kinds.txt with the rows of the reader gives no difference", kinds.plugin_differences(table, same) == []
        )
        planted = Path(work) / "planted.txt"
        planted.write_text("".join([rows[1], rows[0], *rows[3:], "kind quarantine planted-kind\n"]), encoding="utf-8")
        problems = kinds.plugin_differences(table, planted)
        expect(
            "a planted kinds.txt with a missing row and a row of no kind gives the two differences",
            len(problems) == 2 and "planted-kind" in problems[0] and rows[2].split()[2] in problems[1],
        )
        order = Path(work) / "order.txt"
        order.write_text("".join([rows[1], rows[0], *rows[2:]]), encoding="utf-8")
        expect(
            "a planted kinds.txt with two rows in a different order gives the difference of the order",
            kinds.plugin_differences(table, order) == ["the plugin gives the rows of kinds.def in a different order"],
        )
    build = os.environ.get(BUILD_VARIABLE, "")
    built = Path(build) / KINDS_FILE
    expect(f"{BUILD_VARIABLE} names a build with the kinds.txt of its plugin", bool(build) and built.is_file())
    if build and built.is_file():
        expect(
            "the plugin of the build gives the rows of the reader in the same order",
            kinds.plugin_differences(table, built) == [],
        )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (read_cases, owner_cases, refused_cases, plugin_cases))
