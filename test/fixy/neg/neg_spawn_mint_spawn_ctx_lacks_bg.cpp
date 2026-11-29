// mint_spawn forwards to the spawning arm of the fork, which starts one
// thread per child.  That is background work, so the context has to own
// Effect::Bg.  A foreground context is refused here rather than one layer
// down inside foundation.

#include <fixy/concurrent/Spawn.h>
#include <foundation/permissions/Permission.h>

#include <type_traits>
#include <utility>

namespace eff = foundation::effects;
namespace perm = foundation::permissions;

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
using FgCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test>>;
}  // namespace

int main() {
    FgCtx ctx{eff::testing::test()};
    auto whole = perm::mint_permission_root<Whole>();
    [[maybe_unused]] auto rebuilt = fixy::spawn::mint_spawn<fixy::spawn::BodyCoupling::Independent, Left, Right>(
        ctx, fixy::concurrent::WorkBudget{}, std::move(whole), [](auto const& /*left_view*/, FgCtx const&) noexcept {},
        [](auto const& /*right_view*/, FgCtx const&) noexcept {});
    return 0;
}
