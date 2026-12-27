// Negative-compile test.  This file must fail to compile.
//
// A body of a visit with no capture reaches each object of its own thread storage.
// With the position of the consumer there, the body can pop from the ring that lends to
// it, and no gate of the body sees it (the pop inside a visit of
// fixy/concurrent/SpscRing.h).
//
// Expected diagnostic: a thread_local object reaches a class that states loan_key_mark.

#include <fixy/concurrent/SpscRing.h>

#include <cstdint>

namespace {

// The one maker of the proofs of the ring.
struct Owner final {
    using Ring = fixy::concurrent::SpscRing<std::uint64_t, 64, Owner>;
};

[[maybe_unused]] thread_local Owner::Ring::DeferredPosition t_kept_position{};

}  // namespace

int main() { return 0; }
