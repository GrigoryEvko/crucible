// Negative compile test.  This file must fail to compile.
//
// The body of the door of both ends captures a const pointer by reference, and the pointer names
// the Box of its channel.  Neither the reference nor the const name protects the Box, so the
// thread of the consumer ends the channel while the producer can still notify.
//
// Expected diagnostic: the deleted owner twin of with_ends, with its reason.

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
}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Parked = cc::ParkedChannel<cc::channel_t<int, 2, decltype(root)>>;
    ::fixy::Box<Parked> channel = ::fixy::mint_box<Parked>(eff::testing::test().alloc);
    auto [producer_token, consumer_token] =
        perm::mint_permission_split<Parked::producer_tag, Parked::consumer_tag>(std::move(root));
    ::fixy::Box<Parked>* const place = &channel;
    cc::with_ends(*channel, std::move(producer_token), std::move(consumer_token),
                  [&ctx, &place](auto producer, auto consumer) noexcept {
                      ::fixy::thread::run_beside(
                          ctx, ::fixy::thread::ThreadOptions{},
                          [own = std::move(producer)](auto const& bg) mutable noexcept { std::move(own).close(bg); },
                          [&ctx, &place, own = std::move(consumer)]() mutable noexcept {
                              static_cast<void>(own.template receive_waiting<cc::SpinFor<0_us>>(ctx));
                              std::move(own).close(ctx);
                              ::fixy::Box<Parked> const last = std::move(*place);
                          })
                          .expect("the thread door starts a producer");
                  });
    return 0;
}
