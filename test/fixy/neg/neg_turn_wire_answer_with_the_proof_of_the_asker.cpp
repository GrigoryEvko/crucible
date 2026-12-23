// Negative-compile test.  This file must fail to compile.
//
// Each side of a wire of turns has a proof of its own (fixy/concurrent/TurnWire.h).  A side
// that answers its own question would write a line that the other side writes.
//
// Expected diagnostic: the proof of the asker does not convert to the proof of the answerer.

#include <fixy/concurrent/TurnWire.h>

namespace {

// The one maker of the proofs of the wire.
struct Owner final {
    using Wire = fixy::concurrent::TurnWire<int, int, Owner>;

    [[maybe_unused]] static void answer_as_the_asker(Wire& wire, Wire::AnswererPosition& own) noexcept {
        wire.answer_proven(Wire::asker_proof{}, own, 1);
    }
};

}  // namespace

int main() { return 0; }
