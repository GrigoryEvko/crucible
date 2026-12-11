// The canonical form of a row read the variable template
// canonical_effect_pack_v, the sorted atoms of a pack and their count.  This
// file gives the pack of IO the count 0, in an opt-out region of the class
// PROBE.  On the variable template the forge compiled: the canonical row of
// IO was the empty row, Computation<Row<>>::then of a step of IO gave
// Computation<Row<>>, and the gate of extract admitted it.  A set of atoms in
// the function canonical_row_of gives the canonical form, and no variable
// template gives it, so the specialization does not compile.

#include <foundation/Quarantine.h>
#include <foundation/effects/Row.h>

using foundation::effects::Effect;
namespace row_algebra = foundation::effects::detail;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[forges-template-row]: the fixture forges a template of the row algebra, and the compiler refuses it")
template <>
inline constexpr auto row_algebra::canonical_effect_pack_v<Effect::IO> = row_algebra::canonical_effect_pack_v<>;
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
