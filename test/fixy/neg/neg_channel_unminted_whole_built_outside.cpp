// Negative compile test.  This file must fail to compile.
//
// The access door of a merge channel takes a closed proof that no code mints,
// so the door takes no call on a pooled form.  The one constructor of the
// proof is private, and the proof names no friend, so no code builds one.
//
// Expected diagnostic: the constructor of UnmintedWhole is private within
// this context.

#include <fixy/concurrent/PermissionedChannel.h>

namespace {

struct UserTag {};
struct UserBrand {};

using Channel = ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::merge, int, 8, UserTag,
                                                        UserBrand, ::fixy::concurrent::LaneCount{2}>;

}  // namespace

int main() {
    Channel::UnmintedWhole whole{};
    static_cast<void>(whole);
    return 0;
}
