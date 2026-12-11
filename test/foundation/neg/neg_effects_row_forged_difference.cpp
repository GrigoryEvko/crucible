// The difference of two rows was the class template row_difference_impl,
// before its canonical form.  This file gives the difference of the row of IO
// and the empty row the empty row, in an opt-out region of the class PROBE.
// On the class template the forge compiled, and row_difference_t gave that
// row.  The difference is the function row_difference_of, and no class
// template gives it, so the specialization does not compile.

#include <foundation/Quarantine.h>
#include <foundation/effects/Row.h>

using foundation::effects::Effect;
using foundation::effects::Row;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[row-difference-impl]: the fixture forges a template of the row algebra, and the compiler refuses it")
template <>
struct foundation::effects::detail::row_difference_impl<Row<Effect::IO>, Row<>> {
    using type = Row<>;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
