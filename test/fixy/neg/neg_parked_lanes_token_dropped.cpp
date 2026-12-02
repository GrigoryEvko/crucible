// The token of a lane of a parked lanes channel owes a consume: the producer
// door, or close(ctx), which ends the lane and notifies items.  A drop would
// end the lane and notify no one, and a consumer that parks on that lane
// would never wake.  So the drop door refuses the token.

#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/Linear.h>

#include <utility>

namespace {

struct UserTag {};
struct UserBrand {};

using Parked = ::fixy::concurrent::ParkedChannel<::fixy::concurrent::PermissionedChannel<
    ::fixy::concurrent::ChannelForm::lanes, int, 8, UserTag, UserBrand, ::fixy::concurrent::LaneCount{2}>>;

[[maybe_unused]] void drop_a_token(Parked::LaneToken&& token) noexcept { ::foundation::linear::drop(std::move(token)); }

}  // namespace

int main() { return 0; }
