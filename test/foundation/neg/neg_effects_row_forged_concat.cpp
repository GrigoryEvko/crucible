// The difference and the intersection of two rows joined the atoms that they
// kept through the class template row_concat.  This file makes the join of
// the row of IO give the empty row, in an opt-out region of the class PROBE.
// On the class template the forge compiled: the difference of the row of IO
// and the empty row, and the intersection of the row of IO with itself, were
// the empty row.  A set of atoms in row_difference_of and row_intersection_of
// gives the two results, and no class template joins them, so the
// specialization does not compile.

#include <foundation/Quarantine.h>
#include <foundation/effects/Row.h>

using foundation::effects::Effect;
using foundation::effects::Row;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[row-concat]: the fixture forges a template of the row algebra, and the compiler refuses it")
template <>
struct foundation::effects::detail::row_concat<Row<Effect::IO>> {
    using type = Row<>;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
