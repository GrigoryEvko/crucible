// Negative compile test.  This file must fail to compile.
//
// The first body of a fork on threads borrows a channel.  The second body owns the Box of the
// channel and ends it, while the first body can still read the channel.
//
// Expected diagnostic: the reason of mint_permission_fork for a channel of another body.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/PermissionFork.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace {

struct WireTag {};
struct Left;
struct Right;
struct Whole {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<Left, Right>;
};
struct Left {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};

template <class Wire>
void run_both(::fixy::BgLoadCtx const& ctx, Wire& wire, ::fixy::Box<Wire>&& channel) noexcept {
    auto started = cc::mint_permission_fork<Left, Right>(
        ctx, perm::mint_permission_root<Whole>(),
        [&wire](auto const& /*left_view*/, auto const& /*own*/) noexcept { static_cast<void>(wire.capacity()); },
        [owner = std::move(channel)](auto const& /*right_view*/, auto const& /*own*/) mutable noexcept {
            ::fixy::Box<Wire> const last = std::move(owner);
        });
    ::foundation::linear::drop(std::move(started).expect("the fork starts a thread for each child"));
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Wire = cc::channel_t<int, 2, decltype(root)>;
    ::foundation::linear::drop(std::move(root));
    ::fixy::Box<Wire> channel = ::fixy::mint_box<Wire>(eff::testing::test().alloc);
    run_both(ctx, *channel, std::move(channel));
    return 0;
}
