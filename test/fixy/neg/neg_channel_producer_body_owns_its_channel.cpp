// Negative compile test.  This file must fail to compile.
//
// The body of the producer door of a pool channel captures the Box of the channel and ends it.  A
// consumer on another thread can still read the channel then.
//
// Expected diagnostic: the deleted owner twin of with_producer, with its reason.

#include <fixy/Core.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace {
struct PoolTag {};
}  // namespace

int main() {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::pool, PoolTag>>();
    using Pool = cc::channel_t<int, 2, decltype(root)>;
    auto [producer_root, consumer_root] =
        perm::mint_permission_split<Pool::producer_tag, Pool::consumer_tag>(std::move(root));
    ::fixy::Box<Pool> channel =
        ::fixy::mint_box<Pool>(eff::testing::test().alloc, std::move(producer_root), std::move(consumer_root));
    static_cast<void>(cc::with_producer(*channel, eff::testing::test().nondet, [&channel](auto producer) noexcept {
        std::move(producer).close();
        ::fixy::Box<Pool> const last = std::move(channel);
    }));
    return 0;
}
