// Negative compile test.  This file must fail to compile.
//
// The recombined access of a pool channel is a door of the lease of its
// producer root.  The access door of the channel takes the whole of a wire,
// and on a pooled form it takes a closed proof that no code mints.  A whole
// permission of a pool channel names no pool, so a whole of a second root of the
// call site would open the access while producer handles push.  The door
// takes no whole of a pool channel.
//
// Expected diagnostic: no matching function for the access door of the
// channel, because the whole does not convert to the closed proof.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace c = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace {
struct PoolTag {};
auto pool_root() noexcept { return perm::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::pool, PoolTag>>(); }
}  // namespace

using Channel = c::channel_t<int, 8, decltype(pool_root())>;

int main() {
    auto [producer_root, consumer] =
        perm::mint_permission_split<Channel::producer_tag, Channel::consumer_tag>(pool_root());
    Channel channel{std::move(producer_root), std::move(consumer)};
    auto whole = channel.with_recombined_access(pool_root(), [](Channel::RecombinedRing& /*ring*/) noexcept {});
    static_cast<void>(whole);
    return 0;
}
