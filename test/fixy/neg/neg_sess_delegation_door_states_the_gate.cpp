// Negative compile test.  This file must fail to compile.
//
// The members of the delegation door are public, and each states the whole
// gate of mint_delegated_session.  A handle in a loop whose context holds an
// entry set must give the set back at the end of its iteration, so a direct
// call of the door with it is refused by the same gate as the mint.
//
// Expected diagnostic: the door does not accept the handle.
#include <fixy/Ctx.h>
#include <fixy/session/Delegate.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>

#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace neg_sess_delegation_door_states_the_gate_types {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int words = 0;
};
// The one root site of Region, so the set of the session names the brand of
// its root.
[[nodiscard]] inline auto mint_region_root() noexcept {
    return ::foundation::permissions::mint_permission_root<Region>();
}
}  // namespace neg_sess_delegation_door_states_the_gate_types

int main() {
    namespace s = ::fixy::session;
    namespace eff = ::foundation::effects;
    using namespace neg_sess_delegation_door_states_the_gate_types;
    const ::fixy::BgDrainCtx ctx{eff::testing::bg()};
    auto handle = s::mint_permissioned_session<s::Loop<s::Send<int, s::Continue>>>(
        ctx, Wire{}, s::mint_permission_hold(mint_region_root()));
    auto carried = s::DelegationDoor::give(std::move(handle));
    static_cast<void>(carried);
    return 0;
}
