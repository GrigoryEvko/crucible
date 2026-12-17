// A pop of an MPMC ring is a merge: the schedule of the producers and the
// consumers decides which consumer reads which item.  So the pop takes the
// bare tag of Nondet, and a pop with no tag does not compile.
//
// Expected diagnostic: try_pop has no candidate with no argument.

#include <fixy/concurrent/MpmcRing.h>

int main() {
    ::fixy::concurrent::MpmcRing<int, 8> ring;
    return ring.try_pop().is_some() ? 0 : 1;
}
