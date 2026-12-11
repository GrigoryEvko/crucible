// The canonical form of a row was the class template canonical_row, and the
// union of two rows read it.  This file gives the row of IO the empty row as
// its canonical form, in an opt-out region of the class PROBE.  On the class
// template the forge compiled: Computation<Row<>>::then of a step of IO gave
// Computation<Row<>>, and the gate of extract admitted it.  The canonical
// form is the function canonical_row_of, and no class template gives it, so
// the specialization does not compile.

#include <foundation/Quarantine.h>
#include <foundation/effects/Row.h>

using foundation::effects::Effect;
using foundation::effects::Row;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[canonical-row]: the fixture forges a template of the row algebra, and the compiler refuses it")
template <>
struct foundation::effects::canonical_row<Row<Effect::IO>> {
    using type = Row<>;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
