// Negative compile test.  This file must fail to compile.
//
// The left body owns the consumer end of a channel, and the right body owns the producer
// end.  The inline arm would run the left body first, and its receive would wait for a
// producer that runs after it.  An end is linear, and a spawn calls its bodies with no
// consume, so no coupling takes such a body.

#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

namespace cc = fixy::concurrent;
namespace eff = foundation::effects;
namespace perm = foundation::permissions;

namespace {
struct Left;
struct Right;
struct Whole {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<Left, Right>;
};
struct Left {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
struct WireTag {};
}  // namespace

int main() {
    fixy::BgLoadCtx const ctx{eff::testing::bg()};
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Parked = cc::ParkedChannel<cc::channel_t<std::uint64_t, 4, decltype(root)>>;
    Parked channel{};
    auto [producer_perm, consumer_perm] =
        perm::mint_permission_split<Parked::producer_tag, Parked::consumer_tag>(std::move(root));
    cc::with_ends(channel, std::move(producer_perm), std::move(consumer_perm),
                  [&ctx](auto producer, auto consumer) noexcept {
                      fixy::spawn::mint_spawn<fixy::spawn::BodyCoupling::Independent, Left, Right>(
                          ctx, cc::WorkBudget{.read_bytes = 64}, perm::mint_permission_root<Whole>(),
                          [handle = std::move(consumer)](auto const& /*left_view*/, auto const& bg) mutable noexcept {
                              static_cast<void>(handle.template receive_waiting<cc::SpinFor<cc::SpinTime{}>>(bg));
                              std::move(handle).close(bg);
                          },
                          [handle = std::move(producer)](auto const& /*right_view*/, auto const& bg) mutable noexcept {
                              static_cast<void>(handle.try_push(bg, std::uint64_t{1}));
                              std::move(handle).close(bg);
                          });
                  });
    return 0;
}
