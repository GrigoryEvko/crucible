// The consumer side of a pool channel is a pool of shares, and the consumer
// root lives in that pool.  So the consumer door of a pool lends a share with
// the tag of Nondet, and the door that takes a linear consumer token, which a
// wire, a merge and a lanes channel open with, takes no pool.  The token below
// has the brand of the channel, so only the form refuses the door.
//
// Expected diagnostic: with_consumer has no candidate for a pool and a token,
// because the token door refuses a pool (PooledConsumerChannel).

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/permissions/Permission.h>

#include <utility>

namespace {

struct PoolTag {};

namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

using Root = decltype(perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::pool, PoolTag>>());
using Pool = cc::channel_t<int, 8, Root>;
using ConsumerToken = perm::Permission<Pool::consumer_tag, Pool::brand_type>;

[[maybe_unused]] std::size_t open_with_a_token(Pool& channel, ConsumerToken&& token) {
    return cc::with_consumer(channel, std::move(token), [](auto consumer) noexcept { return consumer.capacity(); });
}

}  // namespace

int main() { return 0; }
