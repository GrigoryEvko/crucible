// The lowering probe of the bit doors of the base: the count of the set
// bits, the width and the counts of the zeros of a word of 64 bits
// (foundation/core/Bits.h).  Each function has one door as its body, so the
// object of a level with no instruction for the door holds the call that GCC
// emits in its place (test/lowering/check_lowering.py).

#include <foundation/core/Bits.h>

#include <cstdint>

namespace lowering {

int count_set_bits(std::uint64_t value) noexcept;
int measure_bit_width(std::uint64_t value) noexcept;
int count_leading_zeros(std::uint64_t value) noexcept;
int count_trailing_zeros(std::uint64_t value) noexcept;

}  // namespace lowering

int lowering::count_set_bits(std::uint64_t value) noexcept { return ::foundation::core::popcount(value); }

int lowering::measure_bit_width(std::uint64_t value) noexcept { return ::foundation::core::bit_width(value); }

int lowering::count_leading_zeros(std::uint64_t value) noexcept { return ::foundation::core::countl_zero(value); }

int lowering::count_trailing_zeros(std::uint64_t value) noexcept { return ::foundation::core::countr_zero(value); }
