#pragma once

// The Scalar family: the word of 128 bits and its shifts.
//
//   WideWord                    unsigned __int128, the word of the arithmetic
//                               of 128 bits of the base
//   shift_left_wide(v, n)       v shifted to the left by n bits: v for
//                               n <= 0, and 0 for n >= 128
//   shift_right_wide(v, n)      v shifted to the right by n bits, with zero
//                               bits from the left: v for n <= 0, and 0 for
//                               n >= 128
//
// GCC lowers a shift of unsigned __int128 by a count that it cannot fold to a
// call of __ashlti3 or __lshrti3 of its support library on aarch64.  Each
// door shifts the two halves of 64 bits in line, so no target calls the
// support library.  A count from 1 to 127 shifts each half by the low six
// bits of the count, and bit 6 of the count selects the halves, so GCC gives
// the core with selects and no branch.  For each count from 0 to 127 the
// result is the result of the raw shift, so each target gives the same bits.
//
// Each count is an int, as each count of the family (foundation/core/Bits.h),
// and no input gives an undefined result.  Each half comes from a mask of the
// word, so no cast drops bits in silence.  The header includes only
// <cstdint>, so a light header of the family, such as foundation/core/Float.h,
// can include it.

#include <cstdint>

namespace foundation::core {

__extension__ using WideWord = unsigned __int128;

[[nodiscard]] constexpr WideWord shift_left_wide(WideWord value, int count) noexcept {
    if (count <= 0) return value;
    if (count >= 128) return 0;
    auto const low = static_cast<std::uint64_t>(value & ~std::uint64_t{0});
    auto const high = static_cast<std::uint64_t>((value >> 64U) & ~std::uint64_t{0});
    int const step = count & 63;
    std::uint64_t const moved_low = low << step;
    // (low >> 1) >> (63 - step) is low >> (64 - step), and 0 for a step of 0.
    std::uint64_t const moved_high = (high << step) | ((low >> 1U) >> (63 - step));
    bool const is_past_half = count >= 64;
    std::uint64_t const result_high = is_past_half ? moved_low : moved_high;
    std::uint64_t const result_low = is_past_half ? 0 : moved_low;
    return (WideWord{result_high} << 64U) | result_low;
}

[[nodiscard]] constexpr WideWord shift_right_wide(WideWord value, int count) noexcept {
    if (count <= 0) return value;
    if (count >= 128) return 0;
    auto const low = static_cast<std::uint64_t>(value & ~std::uint64_t{0});
    auto const high = static_cast<std::uint64_t>((value >> 64U) & ~std::uint64_t{0});
    int const step = count & 63;
    std::uint64_t const moved_high = high >> step;
    // (high << 1) << (63 - step) is high << (64 - step), and 0 for a step of 0.
    std::uint64_t const moved_low = (low >> step) | ((high << 1U) << (63 - step));
    bool const is_past_half = count >= 64;
    std::uint64_t const result_low = is_past_half ? moved_high : moved_low;
    std::uint64_t const result_high = is_past_half ? 0 : moved_high;
    return (WideWord{result_high} << 64U) | result_low;
}

}  // namespace foundation::core
