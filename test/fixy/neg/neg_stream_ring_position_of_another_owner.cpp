// Negative-compile test.  This file must fail to compile.
//
// The type of a position names the owner of its ring (the positions of
// fixy/concurrent/StreamRing.h).  A position counts the items of its own ring, so a push
// with it into a ring of another owner would write cells that no pop freed.
//
// Expected diagnostic: the push takes the position of its own owner, and no conversion
// gives one.

#include <fixy/concurrent/StreamRing.h>

namespace {

struct Other final {
    using Ring = fixy::concurrent::StreamRing<int, 8, Other>;
    static Ring::ProducerPosition open(Ring& ring) noexcept { return ring.open_producer(Ring::producer_proof{}); }
};

struct Owner final {
    using Ring = fixy::concurrent::StreamRing<int, 8, Owner>;

    [[maybe_unused]] static bool push_with_the_wrong_position(Ring& ring, Other::Ring& other) noexcept {
        Other::Ring::ProducerPosition own = Other::open(other);
        return ring.try_push_proven(Ring::producer_proof{}, own, 1);
    }
};

}  // namespace

int main() { return 0; }
