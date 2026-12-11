"""narrowing-cast — an explicit cast does not narrow a number in silence.

Rule
    The quarantine plugin of utils/tools/quarantine/ reads each static_cast and
    each functional cast of a number into an integer type, in each body and in
    each initializer before its fold (narrowing.cpp).  A cast is a line when
    the conversion warnings of the tree refuse the same conversion written
    implicit.  The kinds:
      width-cut         an integer or an enumeration into an integer type with
                        fewer bits
      sign-change       a signed value into an unsigned type, or an unsigned
                        value into a signed type of the same number of bits
      float-to-integer  a float into an integer type
    A cast in the body of a door of the base with the mark narrowing_door of
    include/foundation/ByteSeal.h is no line.  The entity of a line is the
    target type and the source type.

Ledger, write
    assay.guard.engines.plugin.linear_family: the ledger counts the lines of
    each directory and kind, a count can only fall, and each count row gives a
    reason.

Usage
    guard check --rule narrowing-cast --build-dir DIR [--warnings-dir DIR]
    guard write --rule narrowing-cast --build-dir DIR [--raise] [--reason TEXT]

Complexity: linear in the lines of the rule.
"""

from collections import Counter

from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.guard.engines.plugin import linear_family, runner

RULE = "narrowing-cast"
REFUSED_KINDS = linear_family.REFUSED_KINDS
ACTIONS = {
    "width-cut": "the cast drops the high bits of the value in silence.  Mask the value to the width of the target, "
    "or use narrow of fixy/Core.h for a checked value, wrapping_narrow for the low bits, or saturating_narrow for a "
    "clamp",
    "sign-change": "the cast changes a negative value, or a value above the range of a signed target, in silence.  "
    "Use narrow of fixy/Core.h for a checked value, wrapping_narrow for the same bits, or saturating_narrow for a "
    "clamp",
    "float-to-integer": "the behavior of the cast is undefined when the truncated value is out of the range of the "
    "target.  Use narrow of fixy/Core.h for a checked value, or saturating_narrow for a clamp",
}


def findings(context: runner.PluginContext) -> list[check_report.Finding]:
    """Give an error for each line of the rule, each count row with no reason and each problem.

    Raises:
        NotApplicable: If the rule does not apply to the build
        BuildError: If the build cannot be read
    """
    return linear_family.line_findings(context, RULE, ACTIONS)


def counts(rule: rule_registry.Rule, context: runner.PluginContext) -> Counter[rule_ledger.Key]:
    """Return the counts of the rule in the build of the context, as its write counts them (the stored counts)."""
    return linear_family.build_counts(rule, context)


def write(rule: rule_registry.Rule, request: runner.WriteRequest) -> int:
    """Write the ledger of the rule from the lines of the builds of the request (the write of linear_family)."""
    return linear_family.write(rule, request, lambda context: counts(rule, context))
