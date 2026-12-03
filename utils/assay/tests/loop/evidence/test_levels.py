"""The test of the level leg of the output digests (assay.loop.evidence.levels).

`guard selftest tests.loop.evidence.test_levels` runs the test.  Each case writes one line.  Exit 0 when each case
holds, else 1.

The cases compare the digest lines of two builds: one value of each NAME in the two builds passes.  A NAME with
another value in the other build, a NAME with two values in one run and a NAME of one build only are findings.
"""

from assay.core import testing
from assay.loop.evidence import levels


def compare_cases(expect: testing.Expect) -> None:
    """Hold the read of the digest lines and the compare of two builds (the run)."""
    same = {"test_golden": levels.values_of("crucible-digest 7 sum_by_tree of float\nother line\n")}
    expect(
        "the read keeps the value of each name",
        same == {"test_golden": {"sum_by_tree of float": frozenset({"7"})}},
    )
    expect("one value of each name in the two builds passes", levels.findings(("v3", same), ("v4", same)) == [])
    other = {"test_golden": levels.values_of("crucible-digest 8 sum_by_tree of float\n")}
    changed = levels.findings(("v3", same), ("v4", other))
    expect(
        "another value at the other level is a finding with the two values and the two builds",
        len(changed) == 1 and "['7'] in v3" in changed[0] and "['8'] in v4" in changed[0],
    )
    split = {"test_scan": levels.values_of("crucible-digest 3 scans\ncrucible-digest 4 scans\n")}
    expect("two values in one run are a finding", len(levels.findings(("v3", split), ("v4", split))) == 1)
    expect("a name of one build only is a finding", len(levels.findings(("v3", same), ("v4", {}))) == 1)


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (compare_cases,))
