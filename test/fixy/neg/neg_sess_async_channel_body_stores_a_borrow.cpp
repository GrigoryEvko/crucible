// The self body of a forked async channel captures a View by reference, so it
// can write a borrow of its thread into an object of the caller, which reads
// it after the join.  The store twin of the mint refuses the body with its
// reason at the call (StoringBody of foundation/core/DoorGates.h).

#include <fixy/session/AsyncChannel.h>

#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <utility>

namespace s = ::fixy::session;
namespace perm = ::foundation::permissions;
namespace eff = ::foundation::effects;

namespace tags {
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
}  // namespace tags

namespace {
using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
struct Job {};
struct RingEnd {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    static constexpr std::size_t channel_capacity = 1;
};
using Sends = s::Send<Job, s::End>;
using Takes = s::Recv<Job, s::End>;
}  // namespace

int main() {
    const BgCtx ctx{eff::testing::bg()};
    ::foundation::core::View<int const> kept{};
    auto back = s::mint_forked_async_channel<Sends, Takes, tags::Left, tags::Right>(
        ctx, perm::mint_permission_root<tags::Whole>(), RingEnd{}, RingEnd{},
        [&kept](auto head, auto const&, auto const&) noexcept {
            static_cast<void>(kept);
            return std::move(head).send(Job{}, [](RingEnd&, Job&) noexcept { return true; });
        },
        [](auto head, auto const&, auto const&) noexcept {
            auto [job, done] = std::move(head).recv([](RingEnd&) noexcept { return ::fixy::some(Job{}); });
            static_cast<void>(job);
            return std::move(done);
        });
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    return 0;
}
