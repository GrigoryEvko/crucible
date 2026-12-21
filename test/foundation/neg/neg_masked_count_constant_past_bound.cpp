// MaskedCount::constant<Count>() takes at most 2^31 elements, so a slot below
// the count plus a probe step below the count fits in 32 bits.  The constant
// count of 2^32 does not compile.

#include <foundation/core/Array.h>

#include <cstddef>

int main() {
    auto const count = ::foundation::core::MaskedCount::constant<std::size_t{1} << 32>();
    return static_cast<int>(count.mask());
}
