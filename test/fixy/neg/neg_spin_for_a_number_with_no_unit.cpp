// Negative compile test.  This file must fail to compile.
//
// A wait policy states its time with its unit, such as SpinFor<500_us> (stated time
// of foundation/os/WaitBudget.h).  A bare number can be a count of nanoseconds or
// of microseconds, so SpinFor refuses it.
//
// Expected diagnostic: no conversion from int to SpinTime.

#include <fixy/concurrent/EventCount.h>

int main() {
    [[maybe_unused]] ::fixy::concurrent::SpinFor<10> const policy{};
    return 0;
}
