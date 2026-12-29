#pragma once

// The bounded recipe of exp of a double, version 1, with the same bits on each
// target and each level of the instruction set.
//
//   fixy::fp::exp_bounded_v1(double)   error of at most 0.511 units in the last
//                                      place
//
// Recipe
//   The reference is fixy::fp::exp (fixy/fp/Exp.h), which is correctly rounded
//   and is the default recipe of exp.  This form has no rounding test and no
//   slow path.  Against fixy::fp::exp, on Zen 4c, a loop over independent inputs
//   takes about 37 percent less time, and one call takes about 15 percent less.
//   The bits of exp_bounded_v1 are a property of its algorithm and not of the
//   function exp, so its name states the version of the algorithm.  The order of
//   the operations and the places of the fma in this header do not change.  A
//   different algorithm takes the name of the next version, and a stored recipe
//   with version 1 keeps its bits.  test_fp_elementary pins the digest of its
//   results on each level, and the results that show a changed operation.
//
// Shared constants
//   The table and each constant come from fixy/fp/Exp.h, so a program that uses
//   both recipes holds one table.  The gate test fp_tables_exp_bounded_v1 computes
//   the values of version 1 and compares them with Exp.h.  When Exp.h takes other
//   values, this header takes a copy of those of version 1.
//
// The function is total.  A NaN gives the canonical quiet NaN
// quiet_nan_of<double>, +inf gives +inf and -inf gives +0.  A result past the
// largest finite value gives +inf, and a result below the smallest subnormal
// value gives +0.  The mode of the register and the operations are those of
// fixy/fp/Exp.h.
//
// Algorithm: the table method of Tang, as in glibc and ARM optimized-routines.
//   k = round(x * 128 / ln2), by the add and the subtract of 0x1.8p52.
//   r = x - k * ln2/128 in two parts, through two fma.  |r| <= ln2/256 and a
//     little more.
//   2^(k/128) = s * (1 + tau): s is the double nearest 2^(j/128) for j = k mod
//     128, with the exponent of k/128 added to its bits, and tail is the double
//     nearest tau.
//   exp(x) = s + s * (tail + r + r^2 * (C2 + r C3) + r^4 * (C4 + r C5)).
//   A result past the normal range scales s by 2^-1009 or 2^1022 and then
//   multiplies by an exact power of two.  A subnormal result first rounds at
//   its own precision through an add of 1 in two parts, so it rounds one time.
//   The fma sites: two in the reduction, four in the polynomial, one in the
//   last step, and three in the cold path of a large result.
//
// Bound
//   `python3 utils/tools/fp_tables.py exp-bounded-v1` proves the bound with exact
//   fractions, and the gate test runs it.  The last fma rounds s (1 + U) one time,
//   which costs half a unit.  The errors of U are at most, in units of 2^-62:
//     1 for each of the rounds of r, of tail + r and of the two sums after it
//     1.19 for tau (exp(r) - 1), which the form leaves out
//     0.10 for the polynomial, with a relative error of 2^-65.35
//     less than 0.01 for the other rounds and the rest of ln2/128
//   So the relative error before the last round is at most 2^-59.59.
//   A normal result has at most 2^53 units, which gives the bound.  A subnormal
//   result has at most 2^52 units, so its error is smaller.
//   The sweep `bench_fp_sweep bounded exp` measures the error against MPFR.

#include <foundation/core/Number.h>
#include <fixy/fp/Exp.h>

#include <cstdint>

namespace fixy::fp::detail {

// The proven bound of the error in units of the last place, rounded up.
inline constexpr double kExpBoundedV1Units = 0.511;

// The parts of the reduction that the path of a large result reads.
struct ExpBoundedScale {
    // The bits of s_j with the exponent of k/128 added.
    std::uint64_t scale_bits = 0;
    // The bits of k + 0x1.8p52: the low 32 bits hold k.
    std::uint64_t shifted_bits = 0;
};

inline namespace CRUCIBLE_SIMD_TARGET {

// exp of an input with 512 <= |x| < 1024: s * (1 + sum) with the exponent of
// s past the normal range.  A positive k scales s down by 2^1009 and the
// result up by 2^1009, and the last multiply overflows to +inf where the
// result does.  A negative k scales s up by 2^1022.  When the scaled result is
// below 1, the final multiply by 2^-1022 gives a subnormal value, so the add
// of 1 in two parts rounds the result at the precision of that subnormal
// value first, and the final multiply is exact.
[[gnu::cold, gnu::noinline, nodiscard]] constexpr double exp_bounded_past_range_(double sum,
                                                                                 ExpBoundedScale reduction) noexcept {
    if ((reduction.shifted_bits & 0x80000000u) == 0) {
        double const scale = __builtin_bit_cast(double, reduction.scale_bits - (std::uint64_t{1009} << 52));
        return ::fixy::fp::detail::fma_of_finite(scale, sum, scale) * 0x1p1009;
    }
    double const scale = __builtin_bit_cast(double, reduction.scale_bits + (std::uint64_t{1022} << 52));
    double result = ::fixy::fp::detail::fma_of_finite(scale, sum, scale);
    if (result < 1.0) {
        double const low = ::fixy::fp::detail::fma_of_finite(scale, sum, scale - result);
        double const high = 1.0 + result;
        double const rest = ((1.0 - high) + result) + low;
        result = (high + rest) - 1.0;
    }
    return result * 0x1p-1022;
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace fixy::fp::detail

namespace fixy::fp {

inline namespace CRUCIBLE_SIMD_TARGET {

[[nodiscard]] constexpr double exp_bounded_v1(double value) noexcept {
    using ::fixy::fp::detail::fma_of_finite;
    std::uint32_t top = detail::exp_top12_(value) & 0x7ffu;
    std::uint32_t constexpr tiny_top = 0x3c9u;  // the top of 2^-54
    std::uint32_t constexpr large_top = 0x408u;  // the top of 512
    std::uint32_t constexpr huge_top = 0x409u;  // the top of 1024
    if (top - tiny_top >= large_top - tiny_top) [[unlikely]] {
        if (top - tiny_top >= 0x80000000u) {
            // |x| < 2^-54: exp(x) rounds to 1, and 1 + x gives that round.
            return 1.0 + value;
        }
        if (top >= huge_top) {
            std::uint64_t const bits = __builtin_bit_cast(std::uint64_t, value);
            if (bits == 0xfff0000000000000ULL) return 0.0;
            if (top >= 0x7ffu)
                return (bits & 0x000fffffffffffffULL) != 0 ? ::foundation::core::quiet_nan_of<double> : value;
            return (bits >> 63) != 0 ? 0.0 : ::foundation::core::infinity_of<double>;
        }
        top = 0;
    }
    double const scaled = detail::kExpInvLn2N * value;
    double rounded = scaled + detail::kExpShift;
    std::uint64_t const shifted_bits = __builtin_bit_cast(std::uint64_t, rounded);
    rounded -= detail::kExpShift;
    double reduced = fma_of_finite(rounded, detail::kExpNegLn2HiN, value);
    reduced = fma_of_finite(rounded, detail::kExpNegLn2LoN, reduced);
    std::uint64_t const index = 2 * (shifted_bits & detail::kExpTableMask);
    double const tail = __builtin_bit_cast(double, detail::kExpTable[index]);
    std::uint64_t const scale_bits = detail::kExpTable[index + 1] + (shifted_bits << (52 - detail::kExpTableBits));
    double const reduced_squared = reduced * reduced;
    double const low_pair = fma_of_finite(reduced, detail::kExpC3, detail::kExpC2);
    double const high_pair = fma_of_finite(reduced, detail::kExpC5, detail::kExpC4);
    double sum = fma_of_finite(reduced_squared, low_pair, tail + reduced);
    sum = fma_of_finite(reduced_squared * reduced_squared, high_pair, sum);
    if (top == 0) [[unlikely]] {
        return detail::exp_bounded_past_range_(sum, detail::ExpBoundedScale{scale_bits, shifted_bits});
    }
    double const scale = __builtin_bit_cast(double, scale_bits);
    return fma_of_finite(scale, sum, scale);
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace fixy::fp
