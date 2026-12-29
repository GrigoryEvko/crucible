// try_receive_freeing of the consumer end of a lanes channel calls freed for each lane whose
// tail the ring publishes.  This freed counts the lanes in a member, and it captures this.
// So it reaches each member of its class, also the View, and a call could store a View of
// its own local there.  The end refuses it, and the reason begins with the cure: capture the
// count alone (LaneFreedCall of fixy/concurrent/LaneRing.h).

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/core/Region.h>

namespace {

struct UserTag {};
struct UserBrand {};

using Channel = ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::lanes, int, 8, UserTag,
                                                        UserBrand, ::fixy::concurrent::LaneCount{2}>;

class Receiver {
    ::foundation::core::View<int const> table_{};
    int freed_ = 0;

public:
    [[nodiscard]] bool receive_one(Channel::ConsumerEnd& consumer) noexcept {
        consumer.try_receive_freeing([this](Channel::lane_index) noexcept { ++freed_; });
        return freed_ != 0 && table_.size() == 0;
    }
};

}  // namespace

int main() { return static_cast<int>(sizeof(Receiver)) == 0; }
