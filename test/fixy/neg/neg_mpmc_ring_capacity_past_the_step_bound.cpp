// An MPMC ring of more than 2^32 cells.  A batch moves a counter by at most
// Capacity tickets, and the ring takes the bound of a step of a wide count
// (the wide counter of fixy/Mutation.h), as the MPSC ring does.  So the ring
// takes at most 2^32 cells (WideStepBound).
//
// The capacity 8589934592 is 2^33, a power of two, so only the bound of the
// step can refuse it.

#include <fixy/concurrent/MpmcRing.h>

int main() { return ::fixy::concurrent::MpmcRing<int, 8589934592>::capacity() == 0 ? 1 : 0; }
