"""lifetime-twin — each parameter that claims a lifetime bound has the deleted overload that enforces it.

Rule
    GCC 16 does not read clang::lifetimebound or gnu::lifetimebound, and no
    compiler checks a lifetime bound.  A deleted overload that takes an
    rvalue reference at the same index refuses a temporary at the call.  It
    is the better match for a prvalue argument.  CRUCIBLE_LIFETIMEBOUND of
    foundation/Platform.h gives the attribute quarantine::lifetimebound, and
    the quarantine plugin reads it (utils/tools/quarantine/declaration.cpp,
    the rule lifetime-twin):
      missing-twin   a marked parameter with no twin.  The twin of the
                     parameter at index I of a function F is a deleted
                     overload of F.  It is in the scope of F and in the file
                     of the parameter.  It takes as many parameters as F,
                     or ends with a pack.  At index I it takes an rvalue
                     reference to the type of the parameter, or to a
                     template parameter
      missing-mark   a parameter by a const reference that a return of its
                     function borrows through a door of the base, with no
                     marker and no overload that takes an rvalue at its index
                     (declaration.cpp, the borrowed parameters)
      unmarked-store a parameter with no marker whose borrow the body of its
                     function stores in the object of a different parameter
                     or of this, when a caller can lack the body: a function
                     of external linkage with no inline body and no template
                     (live.cpp, the stores of a borrow).  A caller with no
                     body reads the marker alone.  A parameter whose address
                     the body keeps in static storage is one too (keep.cpp,
                     the static stores).  There the marker counts only when
                     it can state nothing else: the result holds no borrow,
                     and no other parameter names an object that can keep one
      mark-mismatch  a parameter that the marker marks on one declaration of
                     a function and not on its definition
                     (declaration.cpp, the marks of the declarations)
    A marker on a declaration that is no parameter is a compile error in
    each build.  The rule reads the lines in the scope of its row of
    utils/registry.txt.

    The rule has no ledger, and each finding is an error.  Each problem of the
    census of the runner is an error too.  No configuration of the landing
    gate compiles crucible_fallback.cpp and the shards of register.cpp, so the
    vessel step of the gate checks the rule over the objects of the vessel
    targets (assay.loop.gate, the vessel).  The plant plant-vessel holds a
    finding at a path of vessel/torch.

Usage
    guard check --rule lifetime-twin --build-dir DIR [--warnings-dir DIR]

Complexity: linear in the lines of the rule.
"""

from assay.core import report as check_report
from assay.guard.engines.plugin import declarations, runner

RULE = "lifetime-twin"
ACTIONS = {
    "missing-twin": "claims a lifetime bound, and no deleted overload refuses a temporary there.  Declare the "
    "overload with an rvalue reference at that index and `= delete`, beside the function",
    "missing-mark": "is a parameter by a const reference that a return borrows, so a temporary argument ends before "
    "the result.  Mark the parameter with CRUCIBLE_LIFETIMEBOUND and declare its deleted twin, or return a value "
    "that owns its storage",
    "unmarked-store": "is a parameter whose borrow the body stores in a different object, and a caller in a second "
    "unit cannot see that store.  Mark the parameter with CRUCIBLE_LIFETIMEBOUND on each declaration, for this as an "
    "explicit object parameter `this Self& self CRUCIBLE_LIFETIMEBOUND`, or store a value that owns its storage.  For "
    "static storage the mark counts only in a function whose result holds no borrow and that gets no second object "
    "that can keep one",
    "mark-mismatch": "has CRUCIBLE_LIFETIMEBOUND on one declaration of the function and not on its definition, and a "
    "caller reads the declaration that it sees.  Give each declaration the same marks",
}


def findings(context: runner.PluginContext) -> list[check_report.Finding]:
    """Give one error for each finding of the four kinds, and each problem of the census.

    Raises:
        NotApplicable: If the rule does not apply to the build
        BuildError: If the build cannot be read
    """
    return declarations.rule_findings(context, RULE, ACTIONS)
