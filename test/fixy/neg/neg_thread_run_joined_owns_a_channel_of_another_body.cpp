// Negative compile test.  This file must fail to compile.
//
// The first body of run_joined owns the Box of a wire and closes its consumer, and then it ends the
// Box.  The second body borrows the wire and closes the producer.  The end of a wire gives its role
// back after the other side can see the end, so that last touch can read a dead object.
//
// Expected diagnostic: the reason of run_joined for a channel of another body.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace {

struct WireTag {};

template <class Wire>
void consume_and_end(::fixy::Box<Wire> owner,
                     perm::Permission<typename Wire::consumer_tag, typename Wire::brand_type>&& token) noexcept {
    cc::with_consumer(*owner, std::move(token), [](auto consumer) noexcept {
        while (!consumer.try_receive().template is<cc::StreamEnded>()) {}
        ::foundation::linear::drop(std::move(consumer));
    });
}

template <class Wire>
void run_both(::fixy::BgLoadCtx const& ctx, Wire& wire, ::fixy::Box<Wire>&& channel,
              perm::Permission<typename Wire::producer_tag, typename Wire::brand_type>&& out,
              perm::Permission<typename Wire::consumer_tag, typename Wire::brand_type>&& in) noexcept {
    ::fixy::thread::run_joined(
        ctx, ::fixy::thread::ThreadOptions{},
        [owner = std::move(channel), token = std::move(in)]() mutable noexcept {
            consume_and_end(std::move(owner), std::move(token));
        },
        [&wire, token = std::move(out)]() mutable noexcept {
            cc::with_producer(wire, std::move(token), [](auto producer) noexcept { std::move(producer).close(); });
        })
        .expect("the thread door starts both sides");
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Wire = cc::channel_t<int, 2, decltype(root)>;
    ::fixy::Box<Wire> channel = ::fixy::mint_box<Wire>(eff::testing::test().alloc);
    auto [producer_token, consumer_token] =
        perm::mint_permission_split<Wire::producer_tag, Wire::consumer_tag>(std::move(root));
    run_both(ctx, *channel, std::move(channel), std::move(producer_token), std::move(consumer_token));
    return 0;
}
