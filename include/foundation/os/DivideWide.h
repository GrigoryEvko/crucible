#pragma once

// The door of the ISA of the division of 128 bits by 64 bits: the quotient
// of the word high:low by a divisor, when the high half is below the
// divisor.
//
//   divide_wide_word(high, low, divisor)
//                          the quotient, which fits 64 bits because the high
//                          half is below the divisor
//
// Targets
//   x86_64     one DIVQ, which divides RDX:RAX by its operand.  A high half
//              below the divisor gives a quotient that fits RAX, so the
//              instruction raises no divide error
//   aarch64    no instruction divides 128 bits.  A divisor below 2^32 takes
//              two UDIV of 64 bits: each dividend is a remainder below the
//              divisor and 32 bits of the low half.  A wider divisor takes
//              the binary long division of 64 steps
//   constant evaluation
//              the division of unsigned __int128, which the compiler folds
//
// So no target calls __udivti3 of libgcc, and a program that divides a
// product of 128 bits needs no runtime library of the compiler for it.  The
// door tests nothing: divide_wide of foundation/core/Arithmetic.h, its one
// caller, tests the precondition first.
//
// This header is in the floor layer F0_os of utils/rule-table.txt.

#include <cstdint>

namespace foundation::os::detail {

// The two forms of aarch64 are on each target, so the check file of this
// header holds them to the division of unsigned __int128 on each host.

// The quotient of high:low by a divisor of at least 2^32, by binary long
// division.  The remainder stays below the divisor.  A shift that carries
// out of the remainder gives a value of at least 2^64, which is above the
// divisor, so the step subtracts the divisor, and the difference fits 64
// bits.  Complexity: 64 steps.
[[nodiscard]] constexpr std::uint64_t divide_wide_by_steps_(std::uint64_t high, std::uint64_t low,
                                                            std::uint64_t divisor) noexcept {
    std::uint64_t remainder = high;
    std::uint64_t quotient = 0;
    for (std::uint32_t bit = 64; bit-- > 0;) {
        bool const has_carry = (remainder >> 63) != 0;
        remainder = (remainder << 1) | ((low >> bit) & std::uint64_t{1});
        if (has_carry || remainder >= divisor) {
            remainder -= divisor;
            quotient |= std::uint64_t{1} << bit;
        }
    }
    return quotient;
}

// The quotient of high:low by a divisor below 2^32, with two UDIV of 64
// bits.  Each dividend is a remainder below the divisor in the high 32 bits
// and 32 bits of the low half, so each fits 64 bits, and each quotient fits
// 32 bits.
[[nodiscard]] constexpr std::uint64_t divide_wide_by_halves_(std::uint64_t high, std::uint64_t low,
                                                             std::uint64_t divisor) noexcept {
    constexpr std::uint64_t kLowHalf = 0xFFFFFFFFULL;
    std::uint64_t const upper = (high << 32) | (low >> 32);
    std::uint64_t const upper_quotient = upper / divisor;
    std::uint64_t const lower = ((upper % divisor) << 32) | (low & kLowHalf);
    return (upper_quotient << 32) | (lower / divisor);
}

// The quotient of high:low by divisor.  The caller holds high below divisor
// (the door).  Complexity: one DIVQ on x86_64, at most 64 steps on aarch64.
[[nodiscard]] constexpr std::uint64_t divide_wide_word(std::uint64_t high, std::uint64_t low,
                                                       std::uint64_t divisor) noexcept {
    if consteval {
        __extension__ using Wide = unsigned __int128;
        Wide const dividend = (Wide{high} << 64) | Wide{low};
        return static_cast<std::uint64_t>((dividend / divisor) & ~std::uint64_t{0});
    } else {
#if defined(__x86_64__)
        std::uint64_t quotient = low;
        std::uint64_t remainder = high;
        __asm__("divq %[divisor]" : "+a"(quotient), "+d"(remainder) : [divisor] "rm"(divisor) : "cc");
        return quotient;
#elif defined(__aarch64__)
        if (divisor <= 0xFFFFFFFFULL) return divide_wide_by_halves_(high, low, divisor);
        return divide_wide_by_steps_(high, low, divisor);
#else
#error "foundation/os/DivideWide.h has a division only for x86_64 and aarch64, the targets of the tree"
#endif
    }
}

}  // namespace foundation::os::detail
