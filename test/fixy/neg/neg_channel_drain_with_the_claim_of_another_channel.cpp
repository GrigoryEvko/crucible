// Negative compile test.  This file must fail to compile.
//
// Two channels of one type, such as two channels of one call site that runs
// two times, share each type.  The drain is a door of the claim, which holds
// its channel, so the channel has no drain door, and no drain of one channel
// takes the claim of the other channel.
//
// Expected diagnostic: the channel has no member drain.

#include <fixy/concurrent/PermissionedChannel.h>

namespace {

struct UserTag {};
struct UserBrand {};

using Channel =
    ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::wire, int, 8, UserTag, UserBrand>;

[[maybe_unused]] void drain_other(Channel& channel, Channel& other) noexcept {
    Channel::DrainClaim claim = other.claim_drain();
    channel.drain(claim, [](int /*item*/) noexcept {});
}

}  // namespace

int main() { return 0; }
