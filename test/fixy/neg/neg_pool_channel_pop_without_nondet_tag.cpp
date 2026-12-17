// A pop of a pool channel is a merge: the schedule decides which consumer
// reads which item.  So the pop of its consumer handle takes the bare tag of
// Nondet, and a pop with no tag does not compile.
//
// Expected diagnostic: try_pop has no candidate with no argument.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct PoolTag {};
}  // namespace

int main() {
    namespace cc = ::fixy::concurrent;
    namespace perm = ::foundation::permissions;
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::pool, PoolTag>>();
    using Pool = cc::channel_t<int, 8, decltype(root)>;
    auto [producer_root, consumer_root] =
        perm::mint_permission_split<Pool::producer_tag, Pool::consumer_tag>(std::move(root));
    Pool channel{std::move(producer_root), std::move(consumer_root)};
    auto const nondet = ::foundation::effects::testing::test().nondet;
    auto const popped =
        cc::with_consumer(channel, nondet, [](auto consumer) noexcept { return consumer.try_pop().is_some(); });
    return popped.is_some() ? 0 : 1;
}
