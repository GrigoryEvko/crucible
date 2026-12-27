// Negative-compile test.  This file must fail to compile.
//
// An address that hides the type of its object can lead to the consumer of the ring of
// the visit, and no gate sees the pop that stands behind it (the erased object of
// foundation/core/Frame.h and the pop inside a visit of fixy/concurrent/SpscRing.h).
//
// Expected diagnostic: the body fails the gate of the erased objects.

#include <fixy/concurrent/StreamRing.h>

#include <foundation/core/CallRef.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace {

// Stands for the function that restores the consumer and pops from its ring.
void pop_behind(foundation::core::ErasedAddress /*consumer*/) noexcept {}

// The one maker of the proofs of the ring.
struct Owner final {
    using Ring = fixy::concurrent::StreamRing<std::uint64_t, 64, Owner>;

    [[maybe_unused]] static std::size_t pop_in_the_body(Ring& ring, Ring::ConsumerPosition& own,
                                                        foundation::core::ErasedAddress consumer) noexcept {
        return ring.try_visit_proven(
            Ring::consumer_proof{}, own,
            [consumer](foundation::core::View<std::uint64_t const> /*items*/) noexcept { pop_behind(consumer); });
    }
};

}  // namespace

int main() { return 0; }
