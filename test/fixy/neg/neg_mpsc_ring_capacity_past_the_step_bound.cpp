// An MPSC ring of more than 2^32 cells.  A pop moves the tail by at most
// Capacity cells, and the ring takes the bound of a step of a wide count (the
// wide counter of fixy/Mutation.h), as the SPSC ring does.  So the ring takes
// at most 2^32 cells (WideStepBound).
//
// The capacity 8589934592 is 2^33, a power of two, so only the bound of the
// step can refuse it.

#include <fixy/concurrent/MpscRing.h>

namespace c = fixy::concurrent;

namespace {
struct Owner final {};
}  // namespace

int main() { return c::MpscRing<int, 8589934592, Owner>::capacity() == 0 ? 1 : 0; }
