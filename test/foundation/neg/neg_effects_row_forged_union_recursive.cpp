// The union of two rows was the class template row_union_recursive, before
// its canonical form.  This file gives the union of the empty row and the
// row of IO the empty row, in an opt-out region of the class PROBE.  On the
// class template the forge compiled: Computation<Row<>>::then of a step of IO
// gave Computation<Row<>>, and the gate of extract admitted it.  The union is
// the function row_union_of, and no class template gives it, so the
// specialization does not compile.

#include <foundation/Quarantine.h>
#include <foundation/effects/Row.h>

using foundation::effects::Effect;
using foundation::effects::Row;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[row-union-recursive]: the fixture forges a template of the row algebra, and the compiler refuses it")
template <>
struct foundation::effects::detail::row_union_recursive<Row<>, Row<Effect::IO>> {
    using type = Row<>;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
