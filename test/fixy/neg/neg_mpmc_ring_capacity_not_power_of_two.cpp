// An MPMC ring of 12 cells.  The cell of a ticket is a bitwise AND with
// Capacity - 1, which is the ticket modulo Capacity only for a power of two.
// So the ring refuses a capacity that is not a power of two.
//
// Expected diagnostic: the static assertion of the ring names the rule.

#include <fixy/concurrent/MpmcRing.h>

int main() { return ::fixy::concurrent::MpmcRing<int, 12>::capacity() == 0 ? 1 : 0; }
