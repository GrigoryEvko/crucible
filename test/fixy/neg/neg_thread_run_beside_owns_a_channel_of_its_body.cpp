// Negative compile test.  This file must fail to compile.
//
// The body of run_beside borrows a channel and closes its producer.  The continuation owns the Box
// of the channel, and it ends the Box after the end of the stream.  The producer can still notify
// then, so its last touch reads a dead object.  No frame door sees the pair, because each side
// opens its own end in a function of its own.
//
// Expected diagnostic: the reason of run_beside for a channel of another body.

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

struct WireTag {};

template <class Ctx, class Parked>
void produce(Ctx const& ctx, Parked& wire,
             perm::Permission<typename Parked::producer_tag, typename Parked::brand_type>&& token) noexcept {
    cc::with_producer(wire, std::move(token), [&ctx](auto producer) noexcept { std::move(producer).close(ctx); });
}

template <class Ctx, class Parked>
void consume_and_end(Ctx const& ctx, ::fixy::Box<Parked> owner,
                     perm::Permission<typename Parked::consumer_tag, typename Parked::brand_type>&& token) noexcept {
    cc::with_consumer(*owner, std::move(token), [&ctx](auto consumer) noexcept {
        static_cast<void>(consumer.template receive_waiting<cc::SpinFor<0_us>>(ctx));
        std::move(consumer).close(ctx);
    });
}

template <class Parked>
void run_both(::fixy::BgLoadCtx const& ctx, Parked& wire, ::fixy::Box<Parked>&& channel,
              perm::Permission<typename Parked::producer_tag, typename Parked::brand_type>&& out,
              perm::Permission<typename Parked::consumer_tag, typename Parked::brand_type>&& in) noexcept {
    ::fixy::thread::run_beside(
        ctx, ::fixy::thread::ThreadOptions{},
        [&wire, token = std::move(out)](auto const& bg) mutable noexcept { produce(bg, wire, std::move(token)); },
        [&ctx, owner = std::move(channel), token = std::move(in)]() mutable noexcept {
            consume_and_end(ctx, std::move(owner), std::move(token));
        })
        .expect("the thread door starts a producer");
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Parked = cc::ParkedChannel<cc::channel_t<int, 2, decltype(root)>>;
    ::fixy::Box<Parked> channel = ::fixy::mint_box<Parked>(eff::testing::test().alloc);
    auto [producer_token, consumer_token] =
        perm::mint_permission_split<Parked::producer_tag, Parked::consumer_tag>(std::move(root));
    run_both(ctx, *channel, std::move(channel), std::move(producer_token), std::move(consumer_token));
    return 0;
}
