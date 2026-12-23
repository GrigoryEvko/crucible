// Negative-compile test.  This file must fail to compile.
//
// The own tail of a DeferredPosition can lie ahead of the published tail, so the
// position stays beside its ring for the life of the ring (the positions of
// fixy/concurrent/SpscRing.h).  A position that moves out with a consumer would
// take the count of the pops with it, and no later consumer would know them.
//
// Expected diagnostic: a DeferredPosition is pinned, so its move is deleted.

#include <fixy/concurrent/SpscRing.h>

namespace {

// The one maker of the proofs of the ring.
struct Owner final {
    using Ring = fixy::concurrent::SpscRing<int, 8, Owner>;

    [[maybe_unused]] static Ring::DeferredPosition take_away(Ring::DeferredPosition& own) noexcept {
        return static_cast<Ring::DeferredPosition&&>(own);
    }
};

}  // namespace

int main() { return 0; }
