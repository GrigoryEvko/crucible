// Negative compile test.  This file must fail to compile.
//
// The sending side is an object that borrows its channel and holds its token.  The continuation of
// run_beside captures that object by reference and closes the producer.  The body owns the Box of the
// channel and ends it after the end of the stream, while the producer can still notify.  The gate
// follows the borrow that the object holds.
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

template <class Parked>
class Sender final {
    using Token = perm::Permission<typename Parked::producer_tag, typename Parked::brand_type>;

    Parked& wire_;
    ::fixy::Option<Token> token_;

public:
    Sender(Parked& wire, Token&& token) noexcept : wire_{wire}, token_{::fixy::some(std::move(token))} {}

    template <class Ctx>
    void close(Ctx const& ctx) noexcept {
        cc::with_producer(wire_, token_.take().expect("a sender closes one time"),
                          [&ctx](auto producer) noexcept { std::move(producer).close(ctx); });
    }
};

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
    Sender<Parked> sender{wire, std::move(out)};
    ::fixy::thread::run_beside(
        ctx, ::fixy::thread::ThreadOptions{},
        [owner = std::move(channel), token = std::move(in)](auto const& bg) mutable noexcept {
            consume_and_end(bg, std::move(owner), std::move(token));
        },
        [&ctx, &sender]() noexcept { sender.close(ctx); })
        .expect("the thread door starts a consumer");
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
