// Negative compile test.  This file must fail to compile.
//
// A stated time holds at most 2^32 - 1 nanoseconds, about 4.3 seconds.  Its
// literals are consteval, so a longer time stops the compile and does not wrap to
// a short one (stated time of foundation/os/WaitBudget.h).
//
// Expected diagnostic: the expect of the literal, with its reason.

#include <fixy/concurrent/EventCount.h>

using ::fixy::concurrent::operator""_ms;

int main() {
    [[maybe_unused]] ::fixy::concurrent::SpinFor<4295_ms> const policy{};
    return 0;
}
