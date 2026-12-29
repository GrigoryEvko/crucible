"""open-field — no field and no object keeps a byte with no value.

Rule
    A class with no constructor of a user takes no value for a field with no
    initializer, so an object of it can hold a byte with no value, and a later
    read of that byte is not defined.  The quarantine plugin of
    utils/tools/quarantine/ reads each class, each instance of a class template,
    each constructor and each local of a unit (initializer.cpp).  The kinds:
      open-field    a field with no initializer that an object of its class can
                    keep with no value, or that a constructor in the source does
                    not name before its body
      open-object   a local with no initializer of a class with such a field, such
                    as a class of a C header
      open-local    a local of a scalar type, or an array of scalars, with no
                    initializer
    A field whose type gives each byte a value is no finding: a reference, an
    empty class and a class whose constructor does so.  A class that `X x;` cannot
    build is no finding either, such as a class with a const field, with the
    initializer must_be_given or with a constructor that takes each value.  The
    rule reads those finding lines in the
    sections of the objects of the target all of one build
    (assay.guard.engines.plugin.runner, the sections).

    The rule does not judge a padding byte, which is the second half of the axiom
    InitSafe, and it reads no raw memory.

    The plugin makes each finding a compile error in each build and each mode, so
    no object holds a line of the rule.  The rule has no ledger, and each line
    that a report holds is an error.  A region that names the kind covers a
    finding, such as the region of a header that a C compiler reads too, and the
    rule quarantine counts the opted-out finding.  Each problem of the census of
    the runner is an error too.

Usage
    guard check --rule open-field --build-dir DIR [--warnings-dir DIR]
    guard check --engine plugin --build-dir DIR [--warnings-dir DIR]

Complexity: linear in the finding lines of the build.
"""

from assay.core import report as check_report
from assay.guard.engines.plugin import runner

RULE = "open-field"
ACTIONS = {
    "open-field": "has no initializer, and an object of its class can keep it with no value.  "
    "include/foundation/core/MustBeGiven.h gives the three forms of a field.  A constructor of the class names the field "
    "before its body",
    "open-object": "has no initializer, and its class leaves a field with no value.  Write T value{}",
    "open-local": "has no initializer, so a read can find no value.  Declare it where its value is known, or give it "
    "a first value that is right on each path.  When each case of a switch fills it, return the value from each case of a "
    "function of its own",
}


def findings(context: runner.PluginContext) -> list[check_report.Finding]:
    """Give one error for each line of the rule in the build, and each problem of the census.

    Raises:
        NotApplicable: If the rule does not apply to the build
        BuildError: If the build cannot be read
    """
    census = context.census()
    found = census.errors(RULE)
    for item in census.of_rule(RULE):
        action = ACTIONS.get(item.kind, "is a finding of the rule")
        found.append(
            check_report.Finding(
                "error",
                item.file,
                item.line,
                RULE,
                f"{item.entity} {action} (misc/GUIDE.md section II)",
                item.kind,
                item.entity,
            )
        )
    return found
