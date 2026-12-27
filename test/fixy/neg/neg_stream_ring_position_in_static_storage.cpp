// Negative-compile test.  This file must fail to compile.
//
// A body of a visit with no capture reaches each object of static storage.  With the
// position of the consumer there, the body can pop from the ring that lends to it, and
// no gate of the body sees it (the pop inside a visit of fixy/concurrent/SpscRing.h).
//
// Expected diagnostic: a static object reaches a class that states loan_key_mark.

#include <fixy/concurrent/StreamRing.h>

#include <cstdint>

namespace {

// The one maker of the proofs of the ring.
struct Owner final {
    using Ring = fixy::concurrent::StreamRing<std::uint64_t, 64, Owner>;

    [[maybe_unused, nodiscard]] static Ring::ConsumerPosition& kept_position(Ring& ring) noexcept {
        static Ring::ConsumerPosition own = ring.open_consumer(Ring::consumer_proof{});
        return own;
    }
};

}  // namespace

int main() { return 0; }
