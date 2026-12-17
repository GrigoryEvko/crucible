"""abi-boundary — an opt-out region of the class ABI holds only the boundary with a foreign library.

Rule
    The quarantine plugin of utils/tools/quarantine/ reads each statement of
    each body that a build compiles, and it judges each statement inside an
    opt-out region of the class ABI (abi_boundary.cpp).  A statement passes
    when it names a foreign entity: a declaration of the standard library, of
    the C library or of a header outside the source root, such as a header of
    PyTorch or of CPython, or a type that holds one.  A declaration with no
    initializer, a jump and an empty statement pass too.  A return passes,
    with or without a value: a region exists to hand a value across the
    boundary, so its return is the boundary act, and the statements that
    compute the value before it count.  The kinds:
      own-statement  a statement that names no foreign entity and computes on
                     own data
      own-control    a branch or a loop whose condition names no foreign entity
    A region of the class C-HEADER is what a C compiler reads, and the rule
    reads none of its statements.  The entity of a line is the key CLASS[tag]
    of its region.

Ledger, write
    The ledger counts the lines of each directory, kind and region key, a count
    can only fall, and each count row gives a reason
    (assay.guard.engines.plugin.linear_family, the write).  A new region starts
    at 0, so its own code moves out of the region into code of base types.

Usage
    guard check --rule abi-boundary --build-dir DIR [--warnings-dir DIR]
    guard write --rule abi-boundary --build-dir DIR [--raise] [--reason TEXT]

Complexity: linear in the lines of the rule.
"""

from collections import Counter

from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.guard.engines.plugin import declarations, linear_family, runner
from assay.guard.engines.plugin.quarantine import directory_of

RULE = "abi-boundary"
REFUSED_KINDS = linear_family.REFUSED_KINDS
ACTIONS = {
    "own-statement": "the statement computes on own data inside an ABI region.  Move it into a function of base "
    "types outside the region, and give the region only the values that cross the boundary",
    "own-control": "the branch or the loop decides on own data inside an ABI region.  Move the decision into a "
    "function of base types outside the region, and give the region only the values that cross the boundary",
}


def findings(context: runner.PluginContext) -> list[check_report.Finding]:
    """Give an error for each line of the rule, keyed on its directory, kind and region, and each problem.

    The entity of each error is the key of the region of the line, so the ledger counts each region apart.

    Raises:
        NotApplicable: If the rule does not apply to the build
        BuildError: If the build cannot be read
    """
    census = context.census()
    found = census.errors(RULE)
    found += [
        check_report.Finding(
            "error",
            directory_of(item.file),
            item.line,
            RULE,
            linear_family.message(item.text(), item.kind, ACTIONS),
            item.kind,
            item.entity,
        )
        for item in census.of_rule(RULE)
    ]
    found += linear_family.reason_errors(declarations.rule_of(context, RULE), context.root)
    return found


def counts(rule: rule_registry.Rule, context: runner.PluginContext) -> Counter[rule_ledger.Key]:
    """Return the counts of the rule in the build of the context, as its write counts them (the stored counts)."""
    return linear_family.build_counts(rule, context)


def write(rule: rule_registry.Rule, request: runner.WriteRequest) -> int:
    """Write the ledger of the rule from the lines of the builds of the request (the write of linear_family)."""
    return linear_family.write(rule, request, lambda context: counts(rule, context))
