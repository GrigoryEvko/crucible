// Negative compile test.  This file must fail to compile.
//
// Only the joiner of a frame waits for its latch, marks it parked and rearms
// it.  A rearm from another thread could close the latch of a job that a
// thief still runs, so each door of the wait takes the key of the waiter,
// which only the proof of the joiner opens.  A rearm with no key does not
// compile.
//
// Expected diagnostic: no candidate of rearm, with a note on the parameter of
// the key.

#include <fixy/concurrent/WorkerPool.h>

namespace {
struct Owner {};
struct Worker {};
}  // namespace

int main() {
    ::fixy::concurrent::JobFrame<Worker, Owner> const frame{};
    frame.rearm();
    return 0;
}
