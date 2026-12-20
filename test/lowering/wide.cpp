// The lowering probe of the arithmetic of 128 bits of the base: the product
// of two words of 64 bits over a divisor (foundation/core/Arithmetic.h), and
// the shifts of a word of 128 bits by a variable count
// (foundation/core/WideShift.h).  The division door refuses a quotient past
// 64 bits before it divides, and the probe shows each call of the support
// library, such as __udivti3, that the division takes on a target.  Each
// shift is in a cold function, which GCC compiles for size.  There a raw
// shift of unsigned __int128 calls __ashlti3 or __lshrti3 on aarch64, and the
// doors make no call (test/lowering/check_lowering.py).

#include <foundation/Platform.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/WideShift.h>

#include <cstdint>

namespace lowering {

using Wide = ::foundation::core::WideWord;

bool divide_product(std::uint64_t left, std::uint64_t right, std::uint64_t divisor) noexcept;
CRUCIBLE_COLD Wide shift_wide_left(Wide value, int count) noexcept;
CRUCIBLE_COLD Wide shift_wide_right(Wide value, int count) noexcept;

}  // namespace lowering

bool lowering::divide_product(std::uint64_t left, std::uint64_t right, std::uint64_t divisor) noexcept {
    return ::foundation::core::checked_mul_div(left, right, divisor).is_some();
}

lowering::Wide lowering::shift_wide_left(Wide value, int count) noexcept {
    return ::foundation::core::shift_left_wide(value, count);
}

lowering::Wide lowering::shift_wide_right(Wide value, int count) noexcept {
    return ::foundation::core::shift_right_wide(value, count);
}
