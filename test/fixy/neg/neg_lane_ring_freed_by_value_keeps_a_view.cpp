// try_receive_freeing of a ring of lanes calls freed for each lane whose tail it
// publishes.  A callable that takes the index by value gets a copy, but it still can
// store a View of its own local in an Option that it captures by reference.  The caller
// then reads the ended local after the receive.  The receive refuses such a callable
// (LaneFreedCall).

#include <fixy/concurrent/LaneRing.h>

#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>

#include <cstdint>

namespace {

struct LanesOwner final {};
using Ring = ::fixy::concurrent::LaneRing<std::uint64_t, 4, ::fixy::concurrent::LaneCount{2}, LanesOwner>;

[[maybe_unused]] void receive_one(Ring& ring, Ring::ConsumerProof const& proof) noexcept {
    ::foundation::core::Option<::foundation::core::View<int const>> kept{::foundation::core::none};
    static_cast<void>(
        ring.try_receive_freeing(proof, [&kept](Ring::lane_index) noexcept { static_cast<void>(kept.is_some()); }));
}

}  // namespace

int main() { return 0; }
