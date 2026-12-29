// try_pop_freeing of a merge ring calls freed for each lane whose tail it publishes.  A
// callable that holds a View by value, with a call that is not const, can store a View of
// its own local there, and its call for the next lane reads it.  The pop refuses such a
// callable (MergeFreedCall).

#include <fixy/concurrent/MergeRing.h>

#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;

struct Owner final {};
using Ring = cc::MergeRing<std::uint64_t, cc::LaneCells{8}, cc::LaneCount{2}, Owner>;

[[maybe_unused]] bool receive_one(Ring& ring, Ring::ConsumerProof const& proof,
                                  ::foundation::effects::cap::Nondet nondet) noexcept {
    return ring
        .try_pop_freeing(proof, nondet,
                         [kept = ::foundation::core::View<int const>{}](Ring::lane_index) mutable noexcept {
                             kept = ::foundation::core::View<int const>{};
                         })
        .is_some();
}

}  // namespace

int main() { return 0; }
