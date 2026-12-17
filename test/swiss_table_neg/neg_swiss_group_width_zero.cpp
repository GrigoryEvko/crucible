// Negative-compile test. This file must fail to compile.
//
// The Swiss table group width is a fixy::PowerOfTwo of its own domain, and
// its constructor takes only a constant with one bit.  Zero is not a power
// of two.  A zero width makes the probe step and the control-byte load
// invalid.

#include <crucible/SwissTable.h>

#include <cstddef>

int main() {
    constexpr crucible::detail::GroupWidth bad{std::size_t{0}};
    (void)bad;
}
