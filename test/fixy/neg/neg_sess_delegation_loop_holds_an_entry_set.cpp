// Negative compile test.  This file must fail to compile.
//
// A handle inside a loop whose context holds an entry set cannot travel as a
// DelegatedSession: the iteration must give the set back to the loop, so the
// loop keeps the end that it would hand off.  A handle in a loop with no
// entry set delegates at its closed position.
//
// Expected diagnostic: is_delegatable_handle is false for a handle whose loop
// context is a LoopFrame with a set.

#include <fixy/Ctx.h>
#include <fixy/session/Delegate.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>

#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace s = ::fixy::session;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

namespace neg_sess_delegation_loop_holds_an_entry_set_types {
struct Region {
    using permission_row = eff::Row<>;
};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
// The one root site of Region, so the set of the session names the brand of
// its root.
[[nodiscard]] inline auto mint_region_root() noexcept { return perm::mint_permission_root<Region>(); }
using Forever = s::Loop<s::Send<int, s::Continue>>;
}  // namespace neg_sess_delegation_loop_holds_an_entry_set_types

int main() {
    using namespace neg_sess_delegation_loop_holds_an_entry_set_types;
    const ::fixy::BgDrainCtx ctx{eff::testing::bg()};
    auto handle = s::mint_permissioned_session<Forever>(ctx, Wire{}, s::mint_permission_hold(mint_region_root()));
    auto carried = s::mint_delegated_session(std::move(handle));
    static_cast<void>(carried);
    return 0;
}
