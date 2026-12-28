// The compile-time checks of fixy/fp/Erf.h.
//
// Each pin here is also a case of test/fixy/test_fp_elementary.cpp, which runs
// the code of each level, so the constant evaluation and the code give the
// same bits.

#include <fixy/fp/Erf.h>

#include <foundation/core/Scalar.h>

#include <cstdint>

namespace fixy::fp::detail::erf_self_test {

[[nodiscard]] consteval std::uint64_t bits_of(double value) noexcept {
    return ::foundation::core::bit_cast<std::uint64_t>(value);
}

[[nodiscard]] consteval std::uint32_t bits_of(float value) noexcept {
    return ::foundation::core::bit_cast<std::uint32_t>(value);
}

[[nodiscard]] consteval double double_of(std::uint64_t bits) noexcept {
    return ::foundation::core::bit_cast<double>(bits);
}

[[nodiscard]] consteval float float_of(std::uint32_t bits) noexcept {
    return ::foundation::core::bit_cast<float>(bits);
}

// The zeros keep their sign, the smallest subnormal and the largest
// subnormal on the tiny path, 2^-61 at the start of the polynomial near 0,
// 2^-28 on it, 1/16 at the start of the rows, 1/2 and 1 in rows, and the edge
// to 1.  Each value is the correctly rounded value.
static_assert(bits_of(::fixy::fp::erf(-0.0)) == 0x8000000000000000ULL, "erf(-0) must be exactly -0.");
static_assert(bits_of(::fixy::fp::erf(double_of(0x0000000000000001ULL))) == 0x0000000000000001ULL,
              "erf of the smallest subnormal must be the smallest subnormal.");
static_assert(bits_of(::fixy::fp::erf(double_of(0x000FFFFFFFFFFFFFULL))) == 0x00120DD750429B6CULL,
              "erf of the largest subnormal must round one time.");
static_assert(bits_of(::fixy::fp::erf(0x1p-61)) == 0x3C220DD750429B6DULL, "erf(2^-61) must be the pinned value.");
static_assert(bits_of(::fixy::fp::erf(0x1p-28)) == 0x3E320DD750429B6DULL, "erf(2^-28) must be the pinned value.");
static_assert(bits_of(::fixy::fp::erf(0x1p-4)) == 0x3FB207D480E90658ULL, "erf(1/16) must be the pinned value.");
static_assert(bits_of(::fixy::fp::erf(0.5)) == 0x3FE0A7EF5C18EDD2ULL, "erf(1/2) must be the pinned value.");
static_assert(bits_of(::fixy::fp::erf(1.0)) == 0x3FEAF767A741088BULL, "erf(1) must be the pinned value.");
static_assert(bits_of(::fixy::fp::erf(double_of(0x4017AFB48DC96626ULL))) == 0x3FEFFFFFFFFFFFFFULL,
              "erf below the edge to 1 must be the largest double below 1.");
static_assert(bits_of(::fixy::fp::erf(double_of(0x4017AFB48DC96627ULL))) == 0x3FF0000000000000ULL,
              "erf at the edge must be 1.");

// Three hard inputs of erf.wc: the closest of the list, 2^-61.65 units in the
// last place from a midpoint, and two others, each through erf and through the
// slow path alone, so the constant evaluation runs the fixed point too.
static_assert(bits_of(::fixy::fp::erf(double_of(0x3DB51F3182EDB17AULL))) == 0x3DB7D55D48A2FD8DULL,
              "erf of the closest hard input must be the correctly rounded value.");
static_assert(bits_of(erf_accurate_(double_of(0x3DB51F3182EDB17AULL))) == 0x3DB7D55D48A2FD8DULL,
              "the slow path of the closest hard input must be the correctly rounded value.");
static_assert(bits_of(erf_accurate_(double_of(0x3F952B76545CC8EFULL))) == 0x3F97E25651027283ULL,
              "the slow path of a hard input near 0 must be the correctly rounded value.");
static_assert(bits_of(erf_accurate_(double_of(0x3FF3A013A3C71E92ULL))) == 0x3FED59AD1787A7D4ULL,
              "the slow path of a hard input of a row must be the correctly rounded value.");

// A row of the fast path is two whole lines of the cache, and the rows reach
// kErfOneFrom.  The slow rows reach it too.
static_assert(sizeof(ErfRow) == 2 * __GCC_CONSTRUCTIVE_SIZE && alignof(ErfRow) == __GCC_CONSTRUCTIVE_SIZE,
              "a row of kErfRows must be two lines of the cache, aligned to one.");
static_assert(sizeof(ErfRow) == sizeof(ErfRow{}.terms) + sizeof(ErfRow{}.margin),
              "a row of kErfRows must hold only its terms and its margin.");

// The margin of a row covers the inner round of the rounding test, which costs
// up to 2^-53 of the low part, so it is above 2^-53 of the low part of erf(c).
// The worst row needs 2^-69.96 erf(c + 1/32), so each margin is below 2^-69 of
// the next erf(c).  A margin of 0 would let the test pass each wrong result.
[[nodiscard]] consteval bool has_each_row_a_margin() noexcept {
    for (ErfRow const& row : kErfRows) {
        double const low = row.terms[1] < 0.0 ? -row.terms[1] : row.terms[1];
        if (!(row.margin > 0x1p-53 * low && row.margin < 0x1p-69 * (row.terms[0] + 0x1p-4))) return false;
    }
    return true;
}
static_assert(has_each_row_a_margin(), "each row must hold a margin of the size of its error bound.");
static_assert(kErfOneFrom < static_cast<double>(sizeof(kErfRows) / sizeof(kErfRows[0]) + 1) / 16.0,
              "the last row of kErfRows must hold kErfOneFrom.");
static_assert(kErfOneFrom < static_cast<double>(sizeof(kErfSlowRows) / sizeof(kErfSlowRows[0]) + 1) / 8.0,
              "the last row of kErfSlowRows must hold kErfOneFrom.");

// erf_wide_divide_ reads kErfReciprocals at divisor - 1.  A slow row divides
// by k + 1 for k < kErfSlowRowTerms, and the series below 1/8 by n and 2n + 1
// for n < kErfSlowNearTerms, so the table must hold each of them.
constexpr int kErfDivisors = static_cast<int>(sizeof(kErfReciprocals) / sizeof(kErfReciprocals[0]));
static_assert(kErfSlowRowTerms <= kErfDivisors && 2 * kErfSlowNearTerms - 1 <= kErfDivisors,
              "kErfReciprocals must hold each divisor of the slow path.");
static_assert(kErfReciprocals[0][0] == ~0ULL && kErfReciprocals[0][3] == ~0ULL
                  && kErfReciprocals[1][3] == 0x7FFFFFFFFFFFFFFFULL,
              "kErfReciprocals must hold floor((2^256 - 1) / k), the low limb first.");

// The float form: 1/2, 1, a subnormal result, and the edge to 1.
static_assert(bits_of(::fixy::fp::erf(0.5f)) == 0x3F053F7Bu, "erff(1/2) must be the correctly rounded value.");
static_assert(bits_of(::fixy::fp::erf(1.0f)) == 0x3F57BB3Du, "erff(1) must be the correctly rounded value.");
static_assert(bits_of(::fixy::fp::erf(float_of(0x007FFFFFu))) == 0x00906EB9u,
              "erff of the largest subnormal must be the correctly rounded value.");
static_assert(bits_of(::fixy::fp::erf(float_of(0x407AD444u))) == 0x3F7FFFFFu,
              "erff below the edge to 1 must be the largest float below 1.");

// A row of the float table is its terms and no padding, and it fills one
// cache line, so the address of a row is a shift of the index.
static_assert(sizeof(ErfFloatInterval) == sizeof(ErfFloatInterval{}.terms),
              "a row of kErfFloatTable must hold only its terms.");
static_assert(sizeof(ErfFloatInterval) == __GCC_CONSTRUCTIVE_SIZE, "a row of kErfFloatTable must fill one cache line.");
static_assert(static_cast<int>(sizeof(ErfFloatInterval{}.terms) / sizeof(double)) == kErfFloatDegree + 1,
              "a row of kErfFloatTable must hold the terms of degree 0 to kErfFloatDegree.");

// The last interval holds kErfFloatOneFrom, so each |x| below it has a row.
static_assert(static_cast<double>(kErfFloatFirst + kErfFloatIntervals - 1) / 16.0
                  <= static_cast<double>(kErfFloatOneFrom),
              "the last interval of kErfFloatTable must start at or before kErfFloatOneFrom.");
static_assert(static_cast<double>(kErfFloatOneFrom) < static_cast<double>(kErfFloatFirst + kErfFloatIntervals) / 16.0,
              "the last interval of kErfFloatTable must hold kErfFloatOneFrom.");

}  // namespace fixy::fp::detail::erf_self_test
