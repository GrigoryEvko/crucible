// A class takes a bare lock by hand, as a class beside its data did.  The
// lock then guards no data that the type names, and a member that reads the
// data with no lock compiles.  The lock, the try and the unlock of a bare
// lock are private, and only Gate, Locked and the hold of a gate door take
// one.  The try takes no key, so a class can spell it with no mint.

#include <fixy/os/SpinLock.h>

int main() {
    ::fixy::spin::UnwitnessedBlockingLock lock{};
    static_cast<void>(lock.try_lock());
    return 0;
}
