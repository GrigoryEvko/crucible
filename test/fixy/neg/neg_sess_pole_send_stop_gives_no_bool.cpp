// Negative compile test.  This file must fail to compile.
//
// A send over a pole of a channel takes a stop test after its value, and a stop
// test gives a bool.  This call gives a number, so it is no stop test and no
// transport of the caller either.
//
// Expected diagnostic: [Pole_Owns_Its_Transport] at the send, whose text names
// the two calls that a pole takes.

#include <fixy/channels/SubstrateSessionBridge.h>

#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace pole_send_no_stop_fixture {
namespace c = ::fixy::concurrent;
namespace channels = ::fixy::channels;
namespace eff = ::foundation::effects;
struct Tag {};
inline auto channel_root() noexcept {
    return ::foundation::permissions::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::wire, Tag>>();
}
using Channel = c::channel_t<int, 8, decltype(channel_root())>;
}  // namespace pole_send_no_stop_fixture

int main() {
    using namespace pole_send_no_stop_fixture;
    namespace perm = ::foundation::permissions;
    const eff::Ctx<eff::ctx_cap::Fg, eff::Row<>> ctx = eff::testing::foreground();
    Channel channel{};
    auto tokens = perm::mint_permission_split<Channel::producer_tag, Channel::consumer_tag>(channel_root());
    c::with_producer(channel, std::move(tokens.at(::foundation::core::index<0>())), [&ctx](auto producer) noexcept {
        auto head = channels::mint_substrate_session<Channel, channels::Direction::Producer>(ctx, std::move(producer));
        ::fixy::session::HandleFactory::send(std::move(head), ctx, 7, []() noexcept { return 0; });
    });
    return 0;
}
