// The handle holds the region.  The second arm lends it and reaches End
// with the loan open.  The program selects only the first arm, which ends
// with the region owned, so no compiled step sees the open loan.  The
// gate of the permissioned mint visits every arm, so it refuses the
// protocol.

#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>

#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <utility>

namespace s = ::fixy::session;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

namespace unselected_arm_fixture {
struct Region {
    using permission_row = eff::Row<>;
};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
// The one root site of Region, so the protocol names the brand of its root.
[[nodiscard]] inline auto mint_region_root() noexcept { return perm::mint_permission_root<Region>(); }
using Proto =
    s::Select<s::End,
              s::Send<s::Borrowed<int, Region, ::foundation::brand::brand_of_t<decltype(mint_region_root())>>, s::End>>;
}  // namespace unselected_arm_fixture

int main() {
    using namespace unselected_arm_fixture;
    const eff::detail::ctx_witnesses::BgWitness ctx{eff::testing::bg()};
    auto head = s::mint_permissioned_session<Proto>(ctx, Wire{}, s::mint_permission_hold(mint_region_root()));
    auto at_end = std::move(head).select<0>([](Wire&, std::size_t) noexcept { return true; });
    auto [wire, token] = std::move(at_end).close();
    ::foundation::linear::drop(std::move(token));
    static_cast<void>(wire);
    return 0;
}
