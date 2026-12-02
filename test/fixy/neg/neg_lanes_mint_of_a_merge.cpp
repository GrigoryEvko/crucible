// mint_lanes_channel builds a lanes channel and the first set of its lane
// tokens.  A merge has no lanes and takes its producer root in its own
// constructor, so the mint refuses it (LanesChannelOfParts).

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/permissions/Permission.h>

#include <utility>

struct MergeTag {};

int main() {
    namespace cc = ::fixy::concurrent;
    auto root =
        ::foundation::permissions::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::merge, MergeTag>>();
    using Merge = cc::channel_t<int, 8, decltype(root)>;
    auto tokens =
        ::foundation::permissions::mint_permission_split<Merge::producer_tag, Merge::consumer_tag>(std::move(root));
    auto parts = cc::mint_lanes_channel<Merge>(std::move(tokens.at(::foundation::core::index<0>())));
    return 0;
}
