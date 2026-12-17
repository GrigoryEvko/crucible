// Negative compile test.  This file must fail to compile.
//
// Any thread can cancel a scope of a loop, at each instruction, so a read of
// the cancel is a value of the schedule.  The read takes the bare tag of
// Nondet, and a read with no tag does not compile.
//
// Expected diagnostic: no candidate of is_cancelled, with a note on the
// parameter of the tag.

#include <fixy/concurrent/WorkerPool.h>

int main() {
    ::fixy::concurrent::TaskScope scope{};
    return scope.is_cancelled() ? 1 : 0;
}
