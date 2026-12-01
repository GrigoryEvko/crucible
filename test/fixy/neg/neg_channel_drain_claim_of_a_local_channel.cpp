// Negative compile test.  This file must fail to compile.
//
// A function gives back the drain claim of a channel that is a local of its
// frame.  The claim does not move, but the return of the result of the claim
// door builds it in the frame of the caller, so a drain through it reads a
// dead stack frame.  The claim holds a Ref of its channel, so the rule
// view-escape refuses the return.
//
// Expected diagnostic: this function gives back a borrow of the local
// channel.

#include <fixy/concurrent/PermissionedChannel.h>

namespace {

struct UserTag {};
struct UserBrand {};

using Channel =
    ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::wire, int, 8, UserTag, UserBrand>;

[[maybe_unused]] Channel::DrainClaim claim_of_a_local_channel() noexcept {
    Channel channel{};
    return channel.claim_drain();
}

}  // namespace

int main() { return 0; }
