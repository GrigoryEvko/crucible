// The arm of the fork that starts one thread per child runs each body on a
// thread of its own.  The body below keeps a View in a variable of the
// caller that it captures by reference, so the caller would read after the
// join a borrow that the thread of the child made, such as a view of a
// local of that thread.  The fork owns a copy of each body, and its storing
// twin (StoringBody of foundation/core/DoorGates.h) refuses such a body with
// its reason.

#include <fixy/concurrent/PermissionFork.h>
#include <foundation/core/Region.h>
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

// A context that owns the background effect, as the fork asks, so the only
// refusal is the store of the body.
using BgCtx = ::foundation::effects::ExecCtx<::foundation::effects::Bg,
                                             ::foundation::effects::Row<::foundation::effects::Effect::Bg>>;
}  // namespace

int main() {
    auto whole = ::foundation::permissions::mint_permission_root<Whole>();
    ::foundation::core::View<int const> kept{};
    [[maybe_unused]] auto rebuilt = ::fixy::concurrent::mint_permission_fork<Left, Right>(
        BgCtx{::foundation::effects::testing::bg()}, std::move(whole),
        [&kept](auto const& /*left_view*/, auto const& /*ctx*/) noexcept {
            kept = ::foundation::core::View<int const>{};
        },
        [](auto const& /*right_view*/, auto const& /*ctx*/) noexcept {});
    return 0;
}
