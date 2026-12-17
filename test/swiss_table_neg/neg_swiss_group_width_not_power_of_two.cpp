// Negative-compile test. This file must fail to compile.
//
// The Swiss table group width is a fixy::PowerOfTwo of its own domain, and
// its constructor takes only a constant with one bit.  A width that is not a
// power of two breaks the mask and probe arithmetic, which needs a one-hot
// width.

#include <crucible/SwissTable.h>

#include <cstddef>

int main() {
    constexpr crucible::detail::GroupWidth bad{std::size_t{48}};
    (void)bad;
}
