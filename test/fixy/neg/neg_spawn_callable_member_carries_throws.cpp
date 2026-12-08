// mint_spawn refuses a callable that holds the control-flow atom
// fixy::atom::ctrl::throws in a member.  The callable is a plain class,
// so no template argument names the atom.  A walk over the template
// arguments alone does not see it.  The walk over components reads the
// member and finds it.
//
// Sibling of neg_spawn_callable_carries_throws.cpp, where the atom is a
// template argument of the callable.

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
struct SampleException {};
using BgCtx = eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;

template <typename Marker>
struct Marked {};

struct HoldsMarkedMember {
    Marked<fixy::atom::ctrl::throws<SampleException>> marker{};
    void operator()(auto const& /*left_view*/, BgCtx const&) const noexcept {}
};
}  // namespace

int main() {
    BgCtx ctx{eff::testing::bg()};
    auto whole = perm::mint_permission_root<Whole>();
    auto started = fixy::spawn::mint_spawn<fixy::spawn::BodyCoupling::Independent, Left, Right>(
        ctx, fixy::concurrent::WorkBudget{}, std::move(whole), HoldsMarkedMember{},
        [](auto const& /*right_view*/, BgCtx const&) noexcept {});
    [[maybe_unused]] auto rebuilt = std::move(started).expect("the spawn starts its bodies");
    return 0;
}
