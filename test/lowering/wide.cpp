// The lowering probe of the arithmetic of 128 bits of the base: the product
// of two words of 64 bits over a divisor (foundation/core/Arithmetic.h).  The
// door refuses a quotient past 64 bits before it divides, and the probe shows
// each call of the support library, such as __udivti3, that the division
// takes on a target (test/lowering/check_lowering.py).

#include <foundation/core/Arithmetic.h>

#include <cstdint>

namespace lowering {

bool divide_product(std::uint64_t left, std::uint64_t right, std::uint64_t divisor) noexcept;

}  // namespace lowering

bool lowering::divide_product(std::uint64_t left, std::uint64_t right, std::uint64_t divisor) noexcept {
    return ::foundation::core::checked_mul_div(left, right, divisor).is_some();
}
