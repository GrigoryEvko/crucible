// Negative-compile test.  This file must fail to compile.
//
// A ring has one consumer, and its position names the next item that it takes (the
// positions of fixy/concurrent/StreamRing.h).  A copy of the position is a second
// consumer that takes the same items.
//
// Expected diagnostic: the copy of a position is deleted, with its reason.

#include <fixy/concurrent/StreamRing.h>

namespace {

// The one maker of the proofs of the ring.
struct Owner final {
    using Ring = fixy::concurrent::StreamRing<int, 8, Owner>;

    [[maybe_unused]] static bool pop_two_times(Ring& ring) noexcept {
        Ring::ConsumerPosition own = ring.open_consumer(Ring::consumer_proof{});
        Ring::ConsumerPosition second = own;
        return ring.try_pop_proven(Ring::consumer_proof{}, own).is_some()
            && ring.try_pop_proven(Ring::consumer_proof{}, second).is_some();
    }
};

}  // namespace

int main() { return 0; }
