// The arm of the fork that starts one thread per child does background
// work.  The partition is declared, but the foreground context's row has
// no Bg effect, so the fit concept is not satisfied.  The inline arm
// would accept this context.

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

using FgCtx = ::foundation::effects::detail::ctx_witnesses::FgWitness;
}  // namespace

int main() {
    auto whole = ::foundation::permissions::mint_permission_root<Whole>();
    [[maybe_unused]] auto rebuilt = ::fixy::concurrent::mint_permission_fork<Left, Right>(
        ::foundation::effects::testing::foreground(), std::move(whole),
        [](auto const& /*left_view*/, FgCtx const&) noexcept {},
        [](auto const& /*right_view*/, FgCtx const&) noexcept {});
    return 0;
}
