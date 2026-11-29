// An arm of the frame door of an Option can throw.  The arms pass the gates,
// and they are no arms of the door, so the twin of the gates alone gives the
// reason, and it reads no call of the arm with a brand of its own.

#include <foundation/core/Choice.h>

int main() {
    ::foundation::core::Option<int> option = ::foundation::core::some(1);
    return option.with_mut([](auto value) { return *value; }, [] noexcept { return 0; });
}
