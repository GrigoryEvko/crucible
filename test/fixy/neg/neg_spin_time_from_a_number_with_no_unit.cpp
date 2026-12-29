// Negative compile test.  This file must fail to compile.
//
// Only a literal gives a time that is not zero, such as 500_us, and it names its
// unit (stated time of foundation/os/WaitBudget.h).  The constructor that takes a
// count of nanoseconds is private.
//
// Expected diagnostic: the constructor of SpinTime is private.

#include <fixy/concurrent/EventCount.h>

int main() {
    [[maybe_unused]] ::fixy::concurrent::SpinFor<::fixy::concurrent::SpinTime{10}> const policy{};
    return 0;
}
