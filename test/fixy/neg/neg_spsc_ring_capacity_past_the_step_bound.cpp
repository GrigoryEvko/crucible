// A ring of more than 2^32 cells.  The own index of each side of an SPSC ring
// is a wide count (the wide counter of fixy/Mutation.h), and one step of a
// wide count moves at most 2^32 cells.  A batch of a larger ring could step
// the own index by more cells than its type bounds, so the ring takes at most
// 2^32 cells (WideStepBound).
//
// The capacity 8589934592 is 2^33, a power of two, so only the bound of the
// step can refuse it.

#include <fixy/concurrent/SpscRing.h>

namespace c = fixy::concurrent;

struct Owner final {};
int main() { return c::SpscRing<int, 8589934592, Owner>::capacity() == 0 ? 1 : 0; }
