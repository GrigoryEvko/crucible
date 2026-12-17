// Negative compile test.  This file must fail to compile.
//
// The entry of a waiter holds the address of its event count.  An event count
// that is a temporary ends at the end of the full expression, so its entry
// would dangle before the wait.  prepare_wait of a temporary is deleted with
// its reason.
//
// Expected diagnostic: the use of the deleted prepare_wait of a temporary,
// with its reason.

#include <fixy/concurrent/EventCount.h>

int main() {
    ::fixy::concurrent::EventWait const entry = ::fixy::concurrent::EventCount{}.prepare_wait();
    static_cast<void>(entry);
    return 0;
}
