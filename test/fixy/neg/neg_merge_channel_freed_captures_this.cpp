// try_receive_freeing of the consumer of a merge channel calls freed for each lane whose tail
// it published.  This freed counts the lanes in a member, and it captures this.  So it
// reaches each member of its class, also the View, and a call could store a View of its own
// local there.  The consumer refuses it, and the reason begins with the cure: capture the
// count alone (MergeFreedCall of fixy/concurrent/MergeRing.h).

#include <fixy/concurrent/MergeChannel.h>

#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

struct ChannelBrand final {};
using Channel = ::fixy::concurrent::MergeOf<std::uint64_t, ::fixy::concurrent::LaneCells{8},
                                            ::fixy::concurrent::LaneCount{2}>::channel<ChannelBrand>;

class Receiver {
    ::foundation::core::View<int const> table_{};
    int freed_ = 0;

public:
    [[nodiscard]] bool receive_one(Channel::ConsumerEnd& consumer, ::foundation::effects::cap::Nondet nondet) noexcept {
        consumer.try_receive_freeing(nondet, [this](Channel::lane_index) noexcept { ++freed_; });
        return freed_ != 0 && table_.size() == 0;
    }
};

}  // namespace

int main() { return static_cast<int>(sizeof(Receiver)) == 0; }
