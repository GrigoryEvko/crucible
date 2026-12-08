// mint_spawn refuses a callable whose type carries the control-flow atom
// fixy::atom::ctrl::throws.  A noexcept declaration is a promise the
// callable can still break, and a throw out of a child tears through the
// join instead of unwinding it.
//
// The family here is a named one, not the default.  A check that matched
// only the default family would admit this callable.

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
struct MarkedBody {
    void operator()(auto const& /*left_view*/, BgCtx const&) const noexcept {}
};
}  // namespace

int main() {
    BgCtx ctx{eff::testing::bg()};
    auto whole = perm::mint_permission_root<Whole>();
    auto started = fixy::spawn::mint_spawn<fixy::spawn::BodyCoupling::Independent, Left, Right>(
        ctx, fixy::concurrent::WorkBudget{}, std::move(whole), MarkedBody<fixy::atom::ctrl::throws<SampleException>>{},
        [](auto const& /*right_view*/, BgCtx const&) noexcept {});
    [[maybe_unused]] auto rebuilt = std::move(started).expect("the spawn starts its bodies");
    return 0;
}
