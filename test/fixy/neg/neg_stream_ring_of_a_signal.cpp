// Negative-compile test.  This file must fail to compile.
//
// A line of a stream ring holds the bytes of its items (the lines of
// foundation/core/StreamLines.h).  A signal is an empty item with no byte, so a line
// would hold any count of them, and no count of items fills it.
//
// Expected diagnostic: the constraint of the ring refuses a signal.

#include <fixy/concurrent/StreamRing.h>

namespace {

struct Owner final {};
struct StartSignal final {};

}  // namespace

int main() { return fixy::concurrent::StreamRing<StartSignal, 8, Owner>::capacity() == 8 ? 0 : 1; }
