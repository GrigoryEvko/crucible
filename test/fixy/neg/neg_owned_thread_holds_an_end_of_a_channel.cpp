// Negative compile test.  This file must fail to compile.
//
// The body of an owned thread runs past the end of the call that starts it, and so past the end of
// a channel in the frame of that call.  So the mint refuses each way to the channel: a handle, a
// reference to the channel, and the token of a lane.  The thread doors that take one of them join
// before they return.
//
// Expected diagnostic: the text of the verdict for each of the three bodies.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/OwnedThread.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace {

struct WireTag {};
struct LanesTag {};

template <class Body>
void start(Body body) noexcept {
    ::fixy::thread::mint_owned_thread(::fixy::BgLoadCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                      std::move(body))
        .expect("the thread starts")
        .join();
}

}  // namespace

int main() {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Parked = cc::ParkedChannel<cc::channel_t<int, 2, decltype(root)>>;
    Parked wire{};
    auto [producer, consumer] =
        perm::mint_permission_split<Parked::producer_tag, Parked::consumer_tag>(std::move(root));
    cc::with_producer(wire, std::move(producer), [](auto handle) noexcept {
        start([handle = std::move(handle)]() mutable noexcept {
            std::move(handle).close(::fixy::BgLoadCtx{eff::testing::bg()});
        });
    });
    start([&wire]() noexcept { static_cast<void>(wire.is_closed()); });

    auto lanes_root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::lanes, LanesTag>>();
    using Lanes = cc::ParkedChannel<cc::channel_t<int, 8, decltype(lanes_root), cc::LaneCount{1}>>;
    auto [lanes_producer, lanes_consumer] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(lanes_root));
    auto parts = cc::mint_lanes_channel<Lanes>(std::move(lanes_producer));
    auto [token] = parts.take_lanes().expect("the parts hold the first set");
    start([token = std::move(token)]() mutable noexcept {
        std::move(token).close(::fixy::BgLoadCtx{eff::testing::bg()});
    });
    return 0;
}
