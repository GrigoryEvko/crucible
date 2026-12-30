// mint_lanes_channel builds a lanes channel and the first set of its lane
// tokens.  A pool channel has no lanes, and it takes its two roots in its own
// constructor.  So the mint refuses it (LanesChannelOfParts).

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/permissions/Permission.h>

#include <utility>

struct PoolTag {};

int main() {
    namespace cc = ::fixy::concurrent;
    auto root =
        ::foundation::permissions::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::pool, PoolTag>>();
    using Pool = cc::channel_t<int, 8, decltype(root)>;
    auto tokens =
        ::foundation::permissions::mint_permission_split<Pool::producer_tag, Pool::consumer_tag>(std::move(root));
    auto parts = cc::mint_lanes_channel<Pool>(std::move(tokens.at(::foundation::core::index<0>())));
    return 0;
}
