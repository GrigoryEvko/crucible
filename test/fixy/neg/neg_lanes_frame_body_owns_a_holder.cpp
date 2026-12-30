// Negative compile test.  This file must fail to compile.
//
// A class holds the parts of a lanes channel by value, and a Box owns the class.  The body of the
// consumer door gives the Box to its own thread, which ends it after the end of the stream.  The
// close of the lane token can still notify then.  The gate reads what the object of the Box holds,
// so the owner twin of the door takes this body too.
//
// Expected diagnostic: the deleted owner twin of with_consumer, with its reason.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;
using cc::operator""_us;

namespace {

struct LanesTag {};

template <class Parked>
class Holder final {
    cc::LanesChannelParts<Parked> parts_;

public:
    explicit Holder(perm::Permission<typename Parked::producer_tag, typename Parked::brand_type>&& root) noexcept
        : parts_{cc::mint_lanes_channel<Parked>(std::move(root))} {}
    [[nodiscard]] cc::LanesChannelParts<Parked>& parts() & noexcept { return parts_; }
};

}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::lanes, LanesTag>>();
    using Parked = cc::ParkedChannel<cc::channel_t<int, 8, decltype(root), cc::LaneCount{1}>>;
    auto [producer_root, consumer_token] =
        perm::mint_permission_split<Parked::producer_tag, Parked::consumer_tag>(std::move(root));
    ::fixy::Box<Holder<Parked>> holder =
        ::fixy::mint_box<Holder<Parked>>(eff::testing::test().alloc, std::move(producer_root));
    auto [token] = holder->parts().take_lanes().expect("the parts hold the first set");
    cc::with_consumer(holder->parts().channel(), std::move(consumer_token),
                      [&ctx, &holder, lane = std::move(token)](auto consumer) mutable noexcept {
                          ::fixy::thread::run_beside(
                              ctx, ::fixy::thread::ThreadOptions{},
                              [own = std::move(lane)](auto const& bg) mutable noexcept { std::move(own).close(bg); },
                              [&ctx, owner = std::move(holder), own = std::move(consumer)]() mutable noexcept {
                                  static_cast<void>(own.template receive_waiting<cc::SpinFor<0_us>>(ctx));
                                  std::move(own).close(ctx);
                              })
                              .expect("the thread door starts a producer");
                      });
    return 0;
}
