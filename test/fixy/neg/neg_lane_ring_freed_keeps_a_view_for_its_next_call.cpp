// try_receive_freeing of a ring of lanes calls freed for each lane whose tail it
// publishes.  A callable that holds a View by value, with a call that is not const, can
// store a View of its own local there, and its call for the next lane reads it.  The
// receive refuses such a callable (LaneFreedCall).

#include <fixy/concurrent/LaneRing.h>

#include <foundation/core/Region.h>

#include <cstdint>

namespace {

struct LanesOwner final {};
using Ring = ::fixy::concurrent::LaneRing<std::uint64_t, 4, ::fixy::concurrent::LaneCount{2}, LanesOwner>;

[[maybe_unused]] void receive_one(Ring& ring, Ring::ConsumerProof const& proof) noexcept {
    static_cast<void>(ring.try_receive_freeing(
        proof, [kept = ::foundation::core::View<int const>{}](Ring::lane_index) mutable noexcept {
            kept = ::foundation::core::View<int const>{};
        }));
}

}  // namespace

int main() { return 0; }
