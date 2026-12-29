// try_receive_freeing of the consumer end of a lanes channel calls freed for each lane
// whose tail the ring publishes.  A callable that holds a View by value, with a call that
// is not const, can store a View of its own local there, and its call for the next lane
// reads it.  The end refuses such a callable (LaneFreedCall of
// fixy/concurrent/LaneRing.h).

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/core/Region.h>

namespace {

struct UserTag {};
struct UserBrand {};

using Channel = ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::lanes, int, 8, UserTag,
                                                        UserBrand, ::fixy::concurrent::LaneCount{2}>;

[[maybe_unused]] void receive_one(Channel::ConsumerEnd& consumer) noexcept {
    static_cast<void>(consumer.try_receive_freeing(
        [kept = ::foundation::core::View<int const>{}](Channel::lane_index) mutable noexcept {
            kept = ::foundation::core::View<int const>{};
        }));
}

}  // namespace

int main() { return 0; }
