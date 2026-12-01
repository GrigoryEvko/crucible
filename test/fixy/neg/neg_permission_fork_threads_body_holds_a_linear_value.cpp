// The fork that starts one thread per child calls the copy of each body with
// no consume of its captures.  The left body below holds a token by value,
// and it would end the token in its one call.  A fork gives each child its
// token through the WriteView of its body, so a body holds no linear value
// by value.  The linear twin of the fork refuses the body with its reason
// (LinearBody of foundation/core/DoorGates.h), as the inline fork does.

#include <fixy/concurrent/PermissionFork.h>
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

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
struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};

// A context that owns the background effect, as the fork asks, so the only
// refusal is the linear value of the body.
using BgCtx = ::foundation::effects::ExecCtx<::foundation::effects::Bg,
                                             ::foundation::effects::Row<::foundation::effects::Effect::Bg>>;
}  // namespace

int main() {
    namespace fp = ::foundation::permissions;
    auto whole = fp::mint_permission_root<Whole>();
    auto spent = fp::mint_permission_root<Spent>();
    [[maybe_unused]] auto rebuilt = ::fixy::concurrent::mint_permission_fork<Left, Right>(
        BgCtx{::foundation::effects::testing::bg()}, std::move(whole),
        [held = std::move(spent)](auto const& /*left_view*/, auto const& /*ctx*/) mutable noexcept {
            ::foundation::linear::drop(std::move(held));
        },
        [](auto const& /*right_view*/, auto const& /*ctx*/) noexcept {});
    return 0;
}
