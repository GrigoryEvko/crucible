// Negative-compile test.  This file must fail to compile.
//
// Each SPSC ring names an Owner class, the one maker of the proof of each side
// (the proofs of fixy/concurrent/SpscRing.h).  A ring of a void owner would
// have no maker of a proof, and so no door, or a door with no check for a
// second writer.
//
// Expected diagnostic: the constraint of the ring refuses a void owner.

#include <fixy/concurrent/SpscRing.h>

int main() { return fixy::concurrent::SpscRing<int, 8, void>::capacity() == 8 ? 0 : 1; }
