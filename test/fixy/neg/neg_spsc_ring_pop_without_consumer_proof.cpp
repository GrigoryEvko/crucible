// Negative-compile test.  This file must fail to compile.
//
// A pop of an SPSC ring takes the proof of its one consumer (the proofs of
// fixy/concurrent/SpscRing.h).  A pop with no proof would let a second
// consumer write the tail with no type that names one writer.
//
// Expected diagnostic: the ring has no pop that takes no proof.

#include <fixy/concurrent/SpscRing.h>

namespace {

struct Owner final {};

[[maybe_unused]] bool pop_without_a_proof(fixy::concurrent::SpscRing<int, 8, Owner>& ring) noexcept {
    return ring.try_pop().is_some();
}

}  // namespace

int main() { return 0; }
