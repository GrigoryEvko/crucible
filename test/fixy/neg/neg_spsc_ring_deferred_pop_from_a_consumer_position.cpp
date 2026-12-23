// Negative-compile test.  This file must fail to compile.
//
// A ConsumerPosition ends with its holder, and the next consumer starts at the
// published tail (the positions of fixy/concurrent/SpscRing.h).  A deferred pop
// from it would leave its own tail ahead of the published one, so the next
// consumer would get the item a second time.  The pops that defer take a
// DeferredPosition, which stays beside the ring for the life of the ring.
//
// Expected diagnostic: no conversion from a ConsumerPosition to a
// DeferredPosition.

#include <fixy/concurrent/SpscRing.h>

namespace {

// The one maker of the proofs of the ring.
struct Owner final {
    using Ring = fixy::concurrent::SpscRing<int, 8, Owner>;

    [[maybe_unused]] static bool pop_and_forget(Ring& ring) noexcept {
        Ring::ConsumerPosition own = ring.open_consumer(Ring::consumer_proof{});
        return ring.try_pop_deferred_proven<4>(Ring::consumer_proof{}, own).is_some();
    }
};

}  // namespace

int main() { return 0; }
