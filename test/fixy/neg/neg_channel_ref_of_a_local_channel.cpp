// Negative compile test.  This file must fail to compile.
//
// A function gives back a Ref of a channel that is a local of its frame, so
// the caller reads a dead stack frame.  The identity of the channel is an
// address key and holds no borrow, so the rule view-escape reads the Ref as
// a borrow of the local channel and refuses the return.
//
// Expected diagnostic: this function gives back a borrow of the local
// channel.

#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/core/Ref.h>

namespace {

struct UserTag {};
struct UserBrand {};

using Channel =
    ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::wire, int, 8, UserTag, UserBrand>;

[[maybe_unused]] ::foundation::core::Ref<Channel, UserBrand> ref_of_a_local_channel() noexcept {
    Channel channel{};
    return ::foundation::core::to(channel);
}

}  // namespace

int main() { return 0; }
