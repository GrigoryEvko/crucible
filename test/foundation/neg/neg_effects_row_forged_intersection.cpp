// The intersection of two rows was the class template row_intersection_impl,
// before its canonical form.  This file gives the intersection of the row of
// IO with itself the empty row, in an opt-out region of the class PROBE.  On
// the class template the forge compiled, and row_intersection_t gave that
// row.  The intersection is the function row_intersection_of, and no class
// template gives it, so the specialization does not compile.

#include <foundation/Quarantine.h>
#include <foundation/effects/Row.h>

using foundation::effects::Effect;
using foundation::effects::Row;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[row-intersection-impl]: the fixture forges a template of the row algebra, and the compiler refuses it")
template <>
struct foundation::effects::detail::row_intersection_impl<Row<Effect::IO>, Row<Effect::IO>> {
    using type = Row<>;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
