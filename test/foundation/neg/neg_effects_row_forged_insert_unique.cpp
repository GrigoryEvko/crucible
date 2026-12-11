// The union of two rows added each atom of the right row to the left row
// through the class template row_insert_unique.  This file makes the insert
// of IO into the empty row give the empty row, in an opt-out region of the
// class PROBE.  On the class template the forge compiled: the union of the
// empty row and the row of IO was the empty row, Computation<Row<>>::then of
// a step of IO gave Computation<Row<>>, and the gate of extract admitted it.
// The union is the function row_union_of, and no class template gives it, so
// the specialization does not compile.

#include <foundation/Quarantine.h>
#include <foundation/effects/Row.h>

using foundation::effects::Effect;
using foundation::effects::Row;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[row-insert-unique]: the fixture forges a template of the row algebra, and the compiler refuses it")
template <>
struct foundation::effects::detail::row_insert_unique<Row<>, Effect::IO> {
    using type = Row<>;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
