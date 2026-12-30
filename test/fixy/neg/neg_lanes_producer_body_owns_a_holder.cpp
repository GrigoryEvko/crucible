// Negative compile test.  This file must fail to compile.
//
// The door of a lane token names no channel, because the token holds it.  Its body captures the Box
// of a class that holds that channel, and ends it.  The gate reads the class of the channel from the
// token.
//
// Expected diagnostic: the deleted owner twin of the token door, with its reason.

#include <fixy/Core.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/Linear.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace {

struct LanesTag {};

template <class Lanes>
class Holder final {
    cc::LanesChannelParts<Lanes> parts_;

public:
    explicit Holder(perm::Permission<typename Lanes::producer_tag, typename Lanes::brand_type>&& root) noexcept
        : parts_{cc::mint_lanes_channel<Lanes>(std::move(root))} {}
    [[nodiscard]] cc::LanesChannelParts<Lanes>& parts() & noexcept { return parts_; }
};

}  // namespace

int main() {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::lanes, LanesTag>>();
    using Lanes = cc::channel_t<int, 8, decltype(root), cc::LaneCount{1}>;
    auto [producer_root, consumer_token] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    ::foundation::linear::drop(std::move(consumer_token));
    ::fixy::Box<Holder<Lanes>> holder =
        ::fixy::mint_box<Holder<Lanes>>(eff::testing::test().alloc, std::move(producer_root));
    auto [token] = holder->parts().take_lanes().expect("the parts hold the first set");
    static_cast<void>(
        cc::with_producer(eff::testing::test().nondet, std::move(token), [&holder](auto producer) noexcept {
            std::move(producer).close();
            ::fixy::Box<Holder<Lanes>> const last = std::move(holder);
        }));
    return 0;
}
