// mint_lanes_channel takes the producer root of the channel that it builds.  A
// root of another call site has another brand, so its token opens no channel
// of this type, and the mint refuses it.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/permissions/Permission.h>

#include <utility>

struct LanesTag {};

int main() {
    namespace cc = ::fixy::concurrent;
    using RootTag = cc::channel_tag::Whole<cc::ChannelForm::lanes, LanesTag>;
    auto root = ::foundation::permissions::mint_permission_root<RootTag>();
    auto other_root = ::foundation::permissions::mint_permission_root<RootTag>();
    using Lanes = cc::channel_t<int, 8, decltype(root), cc::LaneCount{2}>;
    using OtherLanes = cc::channel_t<int, 8, decltype(other_root), cc::LaneCount{2}>;
    auto other_tokens =
        ::foundation::permissions::mint_permission_split<OtherLanes::producer_tag, OtherLanes::consumer_tag>(
            std::move(other_root));
    auto parts = cc::mint_lanes_channel<Lanes>(std::move(other_tokens.at(::foundation::core::index<0>())));
    static_cast<void>(root);
    return 0;
}
