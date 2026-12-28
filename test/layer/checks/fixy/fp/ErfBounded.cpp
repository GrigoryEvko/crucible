// The compile-time checks of fixy/fp/ErfBounded.h.
//
// Each pin here is also a case of test/fixy/test_fp_elementary.cpp, which runs
// the code of each level, so the constant evaluation and the code give the
// same bits.

#include <fixy/fp/ErfBounded.h>

#include <foundation/core/Scalar.h>

#include <cstdint>

namespace fixy::fp::detail::erf_bounded_self_test {

[[nodiscard]] consteval std::uint64_t bits_of(double value) noexcept {
    return ::foundation::core::bit_cast<std::uint64_t>(value);
}

[[nodiscard]] consteval double double_of(std::uint64_t bits) noexcept {
    return ::foundation::core::bit_cast<double>(bits);
}

// The zero keeps its sign, the largest subnormal and 2^-28 take the two paths
// near zero, 1/2 is at the start of the first interval, 1 is in an interval,
// and the last two are the two sides of the edge to 1.
static_assert(bits_of(::fixy::fp::erf_bounded_v1(-0.0)) == 0x8000000000000000ULL,
              "version 1 must keep the sign of -0.");
static_assert(bits_of(::fixy::fp::erf_bounded_v1(double_of(0x000FFFFFFFFFFFFFULL))) == 0x00120DD750429B6CULL,
              "version 1 must round the result of the largest subnormal one time.");
static_assert(bits_of(::fixy::fp::erf_bounded_v1(0x1p-28)) == 0x3E320DD750429B6DULL,
              "version 1 must give the pinned value at 2^-28.");
static_assert(bits_of(::fixy::fp::erf_bounded_v1(0.5)) == 0x3FE0A7EF5C18EDD2ULL,
              "version 1 must give the pinned value at 1/2.");
static_assert(bits_of(::fixy::fp::erf_bounded_v1(1.0)) == 0x3FEAF767A741088BULL,
              "version 1 must give the pinned value at 1.");
static_assert(bits_of(::fixy::fp::erf_bounded_v1(double_of(0x4017AFB48DC96626ULL))) == 0x3FEFFFFFFFFFFFFFULL,
              "version 1 below the edge to 1 must give the largest double below 1.");
static_assert(bits_of(::fixy::fp::erf_bounded_v1(double_of(0x4017AFB48DC96627ULL))) == 0x3FF0000000000000ULL,
              "version 1 at the edge must give 1.");

// The last interval holds kErfBoundedOneFrom, so each |x| from 1/2 up to it
// has a row.
static_assert(0.5 + static_cast<double>(kErfBoundedIntervals - 1) / 8.0 <= kErfBoundedOneFrom,
              "the last interval of kErfBoundedTable must start at or before kErfBoundedOneFrom.");
static_assert(kErfBoundedOneFrom < 0.5 + static_cast<double>(kErfBoundedIntervals) / 8.0,
              "the last interval of kErfBoundedTable must hold kErfBoundedOneFrom.");

}  // namespace fixy::fp::detail::erf_bounded_self_test
