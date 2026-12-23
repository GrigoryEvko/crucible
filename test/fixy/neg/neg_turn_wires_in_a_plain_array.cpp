// Negative-compile test.  This file must fail to compile.
//
// A thread that goes through an array of wires takes one constant step from wire to wire.
// The prefetcher of the core learns that step, and its requests hold back each message (the
// many wires of fixy/concurrent/TurnWire.h).  A WireRow puts the wires at uneven steps.  So
// a wire has no default constructor, and an array of wires does not compile.
//
// Expected diagnostic: the default constructor of a wire is deleted, with its reason.

#include <fixy/concurrent/TurnWire.h>
#include <foundation/core/Array.h>

namespace {

struct Owner final {};
using Wire = fixy::concurrent::TurnWire<int, int, Owner>;

// The dialogs of a leader with each of its workers.
struct Leader final {
    foundation::core::FixedArray<Wire, 4> wires{};
};

}  // namespace

int main() {
    Leader leader{};
    return leader.wires.size() == 4 ? 0 : 1;
}
