// Negative-compile test.  This file must fail to compile.
//
// A push into an SPSC ring takes the proof of its one producer (the proofs of
// fixy/concurrent/SpscRing.h).  A push with no proof would let a second
// producer write the head and the cells with no type that names one writer.
//
// Expected diagnostic: the ring has no push that takes the item alone.

#include <fixy/concurrent/SpscRing.h>

namespace {

struct Owner final {};

[[maybe_unused]] bool push_without_a_proof(fixy::concurrent::SpscRing<int, 8, Owner>& ring) noexcept {
    return ring.try_push(7);
}

}  // namespace

int main() { return 0; }
