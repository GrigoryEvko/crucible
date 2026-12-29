#pragma once

// The bounded recipe of log of a double, version 1, with the same bits on each
// target and each level of the instruction set.
//
//   fixy::fp::log_bounded_v1(double)   error of at most 0.507 units in the last
//                                      place
//
// Recipe
//   The reference is fixy::fp::log (fixy/fp/Log.h), which is correctly rounded
//   and is the default recipe of log.  This form is its fast path with no
//   rounding test and no slow path.
//   Against fixy::fp::log, on Zen 4c, a loop over independent inputs takes about
//   a fifth less time, and one call takes about 6 to 11 percent less.
//   The bits of log_bounded_v1 are a property of its algorithm and not of the
//   function log, so its name states the version of the algorithm.  A different
//   algorithm takes the name of the next version, and a stored recipe with
//   version 1 keeps its bits.  test_fp_elementary pins the digest of its results
//   on each level.
//
// Shared code
//   The reduction, the two pairs h + l and the tables come from fixy/fp/Log.h, so
//   a program that uses both recipes holds one table.  The gate test
//   fp_tables_log_bounded_v1 compares the tables and the constants of Log.h with
//   those of version 1.  When Log.h takes another pair or another table, this
//   header takes a copy of that of version 1.
//
// The function is total.  ±0 gives -inf, +inf gives +inf, 1 gives +0, and a
// negative value gives the canonical quiet NaN quiet_nan_of<double>, as does a
// NaN.  The mode of the register and the operations are those of fixy/fp/Log.h.
//
// Algorithm
//   For 1 - 2^-9 <= x < 1 + 2^-9, h + l is the pair of the path near 1.  For each
//   other positive finite x, h + l is the pair of the fast path.  The result is
//   the round of h + l.
//
// Bound
//   `python3 utils/tools/fp_tables.py log-bounded-v1` proves the bound with exact
//   fractions, and the gate test runs it.  The round of h + l costs half a unit.
//   The error of the pair of the fast path is at most 2^-69.20, absolute, and it
//   costs most where |log(x)| is smallest: 0.0068 units at 1 + 2^-9.  For
//   |log(x)| >= 2^-4 it costs at most 0.0002 units.  The error of the pair near 1
//   is at most 2^-69.41 |log(x)|, which costs less than 0.0001 units.
//   The sweep `bench_fp_sweep bounded log` measures the error against MPFR.

#include <foundation/core/Number.h>
#include <fixy/fp/DoubleWord.h>
#include <fixy/fp/Log.h>

#include <cstdint>

namespace fixy::fp::detail {

// The proven bound of the error in units of the last place, rounded up.
inline constexpr double kLogBoundedV1Units = 0.507;

}  // namespace fixy::fp::detail

namespace fixy::fp {

inline namespace CRUCIBLE_SIMD_TARGET {

[[nodiscard]] constexpr double log_bounded_v1(double value) noexcept {
    std::uint64_t bits = __builtin_bit_cast(std::uint64_t, value);
    if (bits - detail::kLogNearLow < detail::kLogNearHigh - detail::kLogNearLow) {
        detail::DoubleWord const near = detail::log_near_pair_(value);
        return near.high + near.low;
    }
    std::uint64_t const top = bits >> 48;
    if (top - 0x0010u >= 0x7ff0u - 0x0010u) [[unlikely]] {
        // x below 2^-1022, negative, an infinity or a NaN.
        if ((bits << 1) == 0) return -::foundation::core::infinity_of<double>;
        if (bits == 0x7ff0000000000000ULL) return value;
        if ((top & 0x8000u) != 0 || (top & 0x7ff0u) == 0x7ff0u) return ::foundation::core::quiet_nan_of<double>;
        bits = detail::log_normal_bits_(bits);
    }
    detail::DoubleWord const pair = detail::log_pair_(detail::log_reduce_(bits));
    return pair.high + pair.low;
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace fixy::fp
