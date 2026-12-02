// The token of a lane names its channel, and the producer door of a lanes
// channel takes the token and no channel.  Two channels of one type have
// tokens of one type, so a door that took a channel and a token would let the
// token of a lane of one channel open a second producer of that lane of the
// other channel: two producers of one lane, a race on its head.  No door takes
// a channel and a token, so the call does not compile.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/effects/Effect.h>

#include <utility>

namespace {

struct UserTag {};
struct UserBrand {};

using Lanes = ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::lanes, int, 8, UserTag,
                                                      UserBrand, ::fixy::concurrent::LaneCount{2}>;

[[maybe_unused]] void open_on_another(Lanes& other, Lanes::LaneToken&& token,
                                      ::foundation::effects::cap::Nondet nondet) noexcept {
    static_cast<void>(
        ::fixy::concurrent::with_producer(other, nondet, std::move(token), [](auto /*producer*/) noexcept {}));
}

}  // namespace

int main() { return 0; }
