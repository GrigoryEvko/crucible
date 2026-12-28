// An explicit specialization of Ctx with the structure of the primary
// template: a private source, a private row, and the two member aliases.
// The primary template refuses a row that its source does not permit, but
// the specialization replaces that check along with the class.  IsCtx
// asks WellFormedCtx of the two arguments itself, so a background
// source that claims Init passes no ctx-bound gate.
//
// Expected diagnostic: mint_from_ctx has no candidate, because IsCtx
// refuses the specialization.

#include <foundation/Quarantine.h>
#include <foundation/effects/Capability.h>

namespace {
namespace fe = ::foundation::effects;
using ForeignRow = fe::Row<fe::Effect::Alloc, fe::Effect::Init>;
}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[forges-ctx-row](specialization): the fixture forges Ctx with a row that its source does not permit")
template <>
class foundation::effects::Ctx<fe::Bg, ForeignRow> {
    fe::Bg cap_;
    ForeignRow row_{};

public:
    using cap_type = fe::Bg;
    using row_type = ForeignRow;
    constexpr explicit Ctx(fe::Bg cap) noexcept : cap_{cap} {}
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() {
    fe::Ctx<fe::Bg, ForeignRow> forged{fe::testing::bg()};
    [[maybe_unused]] auto alloc = fe::mint_from_ctx<fe::Effect::Alloc>(forged);
    return 0;
}
