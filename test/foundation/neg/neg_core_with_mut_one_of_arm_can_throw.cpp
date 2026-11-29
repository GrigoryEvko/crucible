// An arm of the frame door of a OneOf can throw.  The arms pass the gates,
// and they are no arms of the door, so the twin of the gates alone gives the
// reason, and it reads no call of the arm with a brand of its own.

#include <foundation/core/OneOf.h>

int main() {
    ::foundation::core::OneOf<int, long> reading{1};
    return reading.with_mut([](auto value) { return *value; }, [](auto) noexcept { return 0; });
}
