// The constant door of a NonZeroCount takes no zero, so no constant count is
// zero.

#include <foundation/core/NonZeroCount.h>

int main() {
    auto const count = ::foundation::core::NonZeroCount::of<0>();
    return static_cast<int>(count.raw());
}
