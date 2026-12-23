// Negative-compile test.  This file must fail to compile.
//
// A ring has one producer, and its position names the next cell that it writes
// (the positions of fixy/concurrent/SpscRing.h).  A copy of the position is a
// second producer that writes the same cells.
//
// Expected diagnostic: the copy of a position is deleted, with its reason.

#include <fixy/concurrent/SpscRing.h>

namespace {

// The one maker of the proofs of the ring.
struct Owner final {
    using Ring = fixy::concurrent::SpscRing<int, 8, Owner>;

    [[maybe_unused]] static bool push_two_times(Ring& ring) noexcept {
        Ring::ProducerPosition own = ring.open_producer(Ring::producer_proof{});
        Ring::ProducerPosition second = own;
        return ring.try_push_proven(Ring::producer_proof{}, own, 1)
            && ring.try_push_proven(Ring::producer_proof{}, second, 2);
    }
};

}  // namespace

int main() { return 0; }
