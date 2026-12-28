// An explicit specialization of Ctx replaces the whole class.  Any
// row spelling that no header instantiated is free to specialize, and the
// replacement below has a public default constructor and holds no
// capability source.  IsCtx reads the structure of the class, so the
// forged scope passes no ctx-bound gate.
//
// Expected diagnostic: mint_from_ctx has no candidate, because IsCtx
// refuses the forged specialization.

#include <foundation/Quarantine.h>
#include <foundation/effects/Capability.h>

namespace {
namespace fe = ::foundation::effects;
using UnusedRow = fe::Row<fe::Effect::IO, fe::Effect::Bg, fe::Effect::IO>;
}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[forges-ctx-capability](specialization): the fixture forges Ctx with no capability source")
template <>
class foundation::effects::Ctx<fe::Bg, UnusedRow> {
public:
    using cap_type = fe::Bg;
    using row_type = UnusedRow;
    constexpr Ctx() noexcept = default;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() {
    fe::Ctx<fe::Bg, UnusedRow> forged{};
    [[maybe_unused]] auto io = fe::mint_from_ctx<fe::Effect::IO>(forged);
    return 0;
}
