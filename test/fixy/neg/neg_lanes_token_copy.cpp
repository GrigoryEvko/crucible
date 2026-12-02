// The token of a lane is the authority of the one producer of its lane, so a
// copy of it would give a second producer of that lane.  The copy is deleted
// with its reason.

#include <fixy/concurrent/PermissionedChannel.h>

namespace {

struct UserTag {};
struct UserBrand {};

using Lanes = ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::lanes, int, 8, UserTag,
                                                      UserBrand, ::fixy::concurrent::LaneCount{2}>;

[[maybe_unused]] void copy_a_token(Lanes::LaneToken const& token) noexcept {
    Lanes::LaneToken const second{token};
    static_cast<void>(second.lane());
}

}  // namespace

int main() { return 0; }
