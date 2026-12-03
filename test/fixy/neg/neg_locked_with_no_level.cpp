// A Locked with no level.  The level is the last template argument of each
// gate, with no default (design note 8 of fixy/os/SpinLock.h), so a new gate
// cannot forget it, and the order of the gates has no hole.

#include <fixy/os/SpinLock.h>

#include <cstdint>

namespace {
struct CountTag final {};
}  // namespace

int main() {
    ::fixy::spin::BlockingLocked<std::uint64_t, CountTag> locked{};
    return static_cast<int>(sizeof(locked));
}
