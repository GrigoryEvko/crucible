// Negative compile test.  This file must fail to compile.
//
// The producer lease of a pool channel holds the binding of its channel, so
// the Option of a withdraw of the producer root is a borrow of the channel.
// A named local that holds that Option is the same borrow.  A function that
// gives the named Option back from the frame that owns the channel would hand
// out a lease of a channel that ended, and the rule view-escape refuses that
// return.
//
// Expected diagnostic: the function gives back a borrow of the local channel.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {

struct PoolTag {};

auto keep_the_named_lease() noexcept {
    namespace cc = ::fixy::concurrent;
    auto root =
        ::foundation::permissions::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::pool, PoolTag>>();
    using Pool = cc::channel_t<int, 8, decltype(root)>;
    auto tokens =
        ::foundation::permissions::mint_permission_split<Pool::producer_tag, Pool::consumer_tag>(std::move(root));
    Pool channel{std::move(tokens.at(::foundation::core::index<0>())),
                 std::move(tokens.at(::foundation::core::index<1>()))};
    auto lease = channel.try_withdraw_producer_root(::foundation::effects::testing::test().nondet);
    return lease;
}

}  // namespace

int main() {
    keep_the_named_lease().expect("the fixture does not run").deposit();
    return 0;
}
