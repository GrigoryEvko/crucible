"""specialization-home — each specialization of a template of the tree stands in the home of its template.

Rule
    C++ has no orphan rule, so each unit can specialize each template that it
    can name.  A specialization of a trait in a different file changes what
    each gate that reads the trait admits, and an explicit specialization of a
    function template gives the function a different body, which is a friend
    of each class that befriends the template.  The quarantine plugin reads
    each class template and variable template of the tree that no home row of
    the rule table governs, and each function template of the tree
    (utils/tools/quarantine/specialization.cpp).  The
    home of a template is the file that defines it, and the check file of a
    header stands where the header stands.  The kinds of its lines:
      specialization    an explicit or partial specialization, an explicit
                        specialization of a function template, or an explicit
                        specialization of a member of an instance, outside the
                        home of a template
      forward-declaration
                        a variable template that a unit declares with extern
                        before its definition.  GCC keeps the place of that
                        declaration as the home, also after the definition
    No template of the tree is open to a different file.  A type extends the
    base with the members of its own definition, such as the niche protocol
    of foundation/core/Choice.h and the word protocol of
    foundation/core/Atomic.h, and with an overload beside its definition.  A
    template of the namespace foundation or fixy that a file outside the base
    declares first is a finding of the rule base-namespace.

    The plugin makes each line a compile error in each build and each mode
    (the errors of specialization.cpp), so no object holds such a line.  A
    test of a forged specialization puts it in an opt-out region of the
    reason class PROBE:, and the rule quarantine counts the opted-out
    finding.  This rule still refuses each such line that a report holds.

Ledger
    utils/ledgers/specialization-home.txt holds no row: a row can admit no
    line, because the compile of each line fails.  A write removes each row.

Usage
    guard check --rule specialization-home --build-dir DIR [--warnings-dir DIR]
    guard write --rule specialization-home --build-dir DIR

Complexity: linear in the lines of the rule.
"""

from assay.core import report as check_report
from assay.guard.engines.plugin import declarations, runner

RULE = "specialization-home"
ACTIONS = {
    "specialization": "is specialized here, outside the file that defines it.  A specialization changes what each "
    "gate that reads the template admits.  Move the specialization into the home of the template.  A type of a "
    "different file states its own facts with the members of its definition",
    "forward-declaration": "is declared here with extern before its definition, so its home moves here and a "
    "specialization beside the declaration is at home.  Include the header that defines the template, and remove the "
    "declaration",
}


def findings(context: runner.PluginContext) -> list[check_report.Finding]:
    """Give one error for each line of the rule, and each problem of the census.

    Complexity: linear in the lines of the rule.

    Raises:
        NotApplicable: If the rule does not apply to the build
        BuildError: If the build cannot be read
    """
    found = context.census().errors(RULE)
    lines = declarations.lines_of(declarations.rule_of(context, RULE), context)
    seen: set[tuple[str, int, str, str]] = set()
    for item in sorted(lines):
        key = (item.file, item.line, item.kind, item.entity)
        if key in seen:
            continue
        seen.add(key)
        action = ACTIONS.get(item.kind, "is a finding of the rule")
        found.append(
            check_report.Finding(
                "error", item.file, item.line, RULE, f"the template {item.entity} {action}", item.kind, item.entity
            )
        )
    return found
