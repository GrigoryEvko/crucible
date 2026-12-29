// Negative compile test.  This file must fail to compile.
//
// A wait states at most 10 milliseconds of spin (kLongestSpin of
// foundation/os/WaitBudget.h).  The author of this wait means 500 microseconds and
// writes milliseconds, and such a wait would hold its core for half a second.
//
// Expected diagnostic: the end of the constant evaluation of the literal, with its
// reason.

#include <fixy/concurrent/EventCount.h>

using ::fixy::concurrent::operator""_ms;

int main() {
    [[maybe_unused]] ::fixy::concurrent::SpinFor<500_ms> const policy{};
    return 0;
}
