// Negative compile test.  This file must fail to compile.
//
// The stealer mint takes a deque of a DequeValue.  A value that is no deque
// gives no stealer end, so no thief reads an object that no protocol of the
// deque guards.
//
// Expected diagnostic: no candidate of mint_chase_lev_stealer for an int.

#include <fixy/concurrent/ChaseLevDeque.h>

int main() {
    int value = 0;
    auto const stealer = ::fixy::concurrent::mint_chase_lev_stealer(value);
    static_cast<void>(stealer);
    return 0;
}
