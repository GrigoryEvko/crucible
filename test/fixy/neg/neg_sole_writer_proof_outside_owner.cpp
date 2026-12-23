// Only the owner of a counter makes the proof of its one writer (the proof of
// the one writer of foundation/SoleWriterProof.h).  A type that is not the owner tries to
// make the proof of the producer of a ring of the owner, so it would publish
// with no check while a second producer writes the same index.

#include <fixy/concurrent/SpscRing.h>

struct Owner {};
using Ring = fixy::concurrent::SpscRing<int, 8, Owner>;
struct OtherCaller {
    [[maybe_unused]] static bool push(Ring& ring, Ring::ProducerPosition& own) noexcept {
        return ring.try_push_proven(Ring::producer_proof{}, own, 1);
    }
};

int main() { return 0; }
