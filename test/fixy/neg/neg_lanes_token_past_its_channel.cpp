// The tokens of a lanes channel hold the binding of their channel, so the
// first set that the parts of the channel give is a borrow of those parts.  A
// function that gives the set back from the frame that owns the parts would
// hand out tokens of a channel that ended, and the rule view-escape refuses
// that return.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/permissions/Permission.h>

#include <utility>

namespace {

struct LanesTag {};

auto keep_the_set() noexcept {
    namespace cc = ::fixy::concurrent;
    auto root =
        ::foundation::permissions::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::lanes, LanesTag>>();
    using Lanes = cc::channel_t<int, 8, decltype(root), cc::LaneCount{2}>;
    auto tokens =
        ::foundation::permissions::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    auto parts = cc::mint_lanes_channel<Lanes>(std::move(tokens.at(::foundation::core::index<0>())));
    return parts.take_lanes();
}

}  // namespace

int main() {
    keep_the_set().expect_none("the fixture does not run");
    return 0;
}
