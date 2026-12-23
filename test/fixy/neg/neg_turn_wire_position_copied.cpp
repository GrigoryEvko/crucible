// Negative-compile test.  This file must fail to compile.
//
// A wire of turns has one asker, and its position knows whose turn it is (the positions of
// fixy/concurrent/TurnWire.h).  A copy of the position is a second asker, whose question
// would overwrite a message under way.
//
// Expected diagnostic: the copy of a position is deleted, with its reason.

#include <fixy/concurrent/TurnWire.h>

namespace {

// The one maker of the proofs of the wire.
struct Owner final {
    using Wire = fixy::concurrent::TurnWire<int, int, Owner>;

    [[maybe_unused]] static void ask_two_times(Wire& wire) noexcept {
        Wire::AskerPosition own = wire.open_asker(Wire::asker_proof{});
        Wire::AskerPosition second = own;
        wire.ask_proven(Wire::asker_proof{}, own, 1);
        wire.ask_proven(Wire::asker_proof{}, second, 2);
    }
};

}  // namespace

int main() { return 0; }
