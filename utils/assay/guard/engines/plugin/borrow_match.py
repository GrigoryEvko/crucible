"""borrow-match — no route of a borrow match that no type sees writes the sum that the match reads.

Rule
    The arm gate of foundation/core/DoorGates.h (call_arm and admit_arm)
    refuses each arm that reaches a writer of the receiver through a capture.
    The quarantine plugin of utils/tools/quarantine/ gives a finding of the
    kind borrow-match for the rest, in each build and each mode (borrow.cpp):
    an assignment, a move, a mutating call or a call that ends an owner of the
    range in the body of a range loop over a sum, the same writes of a static
    receiver in an arm of a borrow match, and a borrow match that calls an arm
    around the gate.  A borrow match carries the annotation
    foundation::linear::borrow_match of include/foundation/Linear.h, such as
    the match of a const Option, Result or OneOf.  The entity of a finding of
    a loop starts with "loop", and the entity of a finding of a door starts
    with "door".  The rule reads those finding lines in the sections of the
    objects of the target all of one build (assay.guard.engines.plugin.runner,
    the sections).  The same line from two objects counts one time.  The entity
    of a write is the kind of the write and the receiver, and for a call that
    ends an owner the callee too.

    The rule has no ledger, and each finding is an error.  A write in an
    opt-out region is a finding of the kind opted-out of the rule quarantine,
    and the ledger of that rule counts it.  Each problem of the census of the
    runner is an error too.

Usage
    guard check --rule borrow-match --build-dir DIR [--warnings-dir DIR]
    guard check --engine plugin --build-dir DIR [--warnings-dir DIR]

Complexity: linear in the finding lines of the build.
"""

from assay.core import report as check_report
from assay.guard.engines.plugin import runner

RULE = "borrow-match"


def findings(context: runner.PluginContext) -> list[check_report.Finding]:
    """Give one error for each finding of the rule borrow-match in the build, and each problem of the census.

    Raises:
        NotApplicable: If the rule does not apply to the build
        BuildError: If the build cannot be read
    """
    census = context.census()
    found = census.errors(RULE)
    for item in census.of_rule(RULE):
        found.append(
            check_report.Finding(
                "error",
                item.file,
                item.line,
                RULE,
                f"a route of a borrow match that no type sees writes the sum that it reads, or a borrow match calls "
                f"an arm around the arm gate ({item.entity}).  Match the rvalue, std::move(sum).match(...), or change "
                f"the sum after the match or the loop, and call each arm of a door through call_arm or admit_arm: the "
                f"write ends or changes the payload while the arm holds a reference into it (misc/GUIDE.md section "
                f"XXII)",
                item.kind,
                item.entity,
            )
        )
    return found
