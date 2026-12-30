// Negative compile test.  This file must fail to compile.
//
// A send over a pole of a channel calls its stop test before each try, and a
// call is no consume.  A stop test that holds a linear value by move would end
// it with no consume, so the send refuses the stop test.
//
// Expected diagnostic: the deleted twin of the send with a stop test, and the
// text of CRUCIBLE_LINEAR_BODY_REFUSAL of foundation/core/DoorGates.h.

#include <fixy/channels/SubstrateSessionBridge.h>

#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace pole_send_stop_fixture {
namespace c = ::fixy::concurrent;
namespace channels = ::fixy::channels;
namespace eff = ::foundation::effects;
struct Tag {};
struct Kept final {
    using permission_row = eff::Row<>;
};
inline auto channel_root() noexcept {
    return ::foundation::permissions::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::wire, Tag>>();
}
using Channel = c::channel_t<int, 8, decltype(channel_root())>;
}  // namespace pole_send_stop_fixture

int main() {
    using namespace pole_send_stop_fixture;
    namespace perm = ::foundation::permissions;
    const eff::Ctx<eff::ctx_cap::Fg, eff::Row<>> ctx = eff::testing::foreground();
    Channel channel{};
    auto tokens = perm::mint_permission_split<Channel::producer_tag, Channel::consumer_tag>(channel_root());
    c::with_producer(channel, std::move(tokens.at(::foundation::core::index<0>())), [&ctx](auto producer) noexcept {
        auto head = channels::mint_substrate_session<Channel, channels::Direction::Producer>(ctx, std::move(producer));
        auto kept = perm::mint_permission_root<Kept>();
        auto sent = ::fixy::session::HandleFactory::send(std::move(head), ctx, 7,
                                                         [held = std::move(kept)]() noexcept { return false; });
        static_cast<void>(sent);
    });
    return 0;
}
