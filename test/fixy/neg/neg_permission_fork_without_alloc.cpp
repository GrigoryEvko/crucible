// The fork on threads joins its children, and the join posts the open envelopes
// of the heap of the caller before it sleeps.  The context below owns Bg and no
// Alloc, so the fit concept is not satisfied.

#include <fixy/concurrent/PermissionFork.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <type_traits>
#include <utility>

namespace {
struct Left;
struct Right;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Left {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};

namespace eff = ::foundation::effects;
using BgOnlyCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;
}  // namespace

int main() {
    auto whole = ::foundation::permissions::mint_permission_root<Whole>();
    [[maybe_unused]] auto rebuilt = ::fixy::concurrent::mint_permission_fork<Left, Right>(
        BgOnlyCtx{eff::testing::bg()}, std::move(whole), [](auto const& /*left_view*/, auto const&) noexcept {},
        [](auto const& /*right_view*/, auto const&) noexcept {});
    return 0;
}
