// The self body of a forked channel captures a View by reference, so it can
// write a borrow of its thread into an object of the caller, which reads it
// after the join.  The store twin of the mint refuses the body with its
// reason at the call (StoringBody of foundation/core/DoorGates.h).

#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>

#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
namespace s = ::fixy::session;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

struct Left;
struct Right;
struct Whole {
    using permission_row = eff::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Left {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};

struct Msg {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
using DrainCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using Proto = s::Send<Msg, s::End>;
}  // namespace

int main() {
    const DrainCtx ctx{eff::testing::bg()};
    auto whole = perm::mint_permission_root<Whole>();
    ::foundation::core::View<int const> kept{};
    auto back = s::mint_forked_channel<Proto, Left, Right>(
        ctx, std::move(whole), Wire{}, Wire{},
        [&kept](auto head, auto const& /*left_view*/, auto const&) noexcept {
            static_cast<void>(kept);
            return std::move(head).send(Msg{}, [](Wire&, Msg&) noexcept { return true; });
        },
        [](auto head, auto const& /*right_view*/, auto const&) noexcept {
            auto [message, done] = std::move(head).recv([](Wire&) noexcept { return ::fixy::some(Msg{}); });
            static_cast<void>(message);
            return std::move(done);
        });
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    return 0;
}
