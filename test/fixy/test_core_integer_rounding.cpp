// Tests of div_ceil, align_up and ilog2 of the Scalar family at run time.
//
// Each result is compared with the property that defines it, in 128-bit
// integers.  The quotient c of div_ceil(a, b) is the least c with c * b >= a
// for a positive b, and with c * b <= a for a negative b.  align_up(v, a) is
// the least multiple of a that is not less than v, or no value when a is not
// a power of two or the multiple is past the maximum.  ilog2(v) is the k with
// 2^k <= v < 2^(k+1), or no value for 0.  The inputs are each pair of 8-bit
// values, the edge values of each width and the values of each magnitude of
// a property (fixy/check/Property.h), which shrinks a failure to a small
// input.
//
// A zero divisor and the minimum by -1 of div_ceil end the process.  Each
// death runs in a child process through expect_dies of the Check family.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>

#include "property_main.h"

#include <cstdint>
#include <type_traits>

namespace {

using ::fixy::check::Draw;
using ::fixy::check::expect_dies;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;

__extension__ using Signed128 = __int128;

// The value, through a call that the optimizer cannot read, so each
// operation runs at run time.
template <class T>
[[gnu::noipa, nodiscard]] T opaque(T value) noexcept {
    return value;
}

template <class T>
[[nodiscard]] bool holds(::fixy::Option<T> result, T expected) noexcept {
    return result.is_some() && static_cast<::fixy::Option<T>&&>(result).value_or(T{0}) == expected;
}

// True when quotient is the ceiling of dividend / divisor: the product of
// the quotient is on the far side of the dividend, and the product of the
// quotient minus 1 is not.
[[nodiscard]] bool is_ceiling(Signed128 dividend, Signed128 divisor, Signed128 quotient) noexcept {
    Signed128 const product = quotient * divisor;
    Signed128 const lower = (quotient - 1) * divisor;
    if (divisor > 0) return product >= dividend && lower < dividend;
    return product <= dividend && lower > dividend;
}

template <class T>
[[nodiscard]] bool is_minimum_by_minus_one(T dividend, T divisor) noexcept {
    if constexpr (std::is_signed_v<T>) {
        return dividend == ::fixy::min_of<T> && divisor == T{-1};
    } else {
        return false;
    }
}

// True when div_ceil gives the ceiling, for each pair that it takes.
template <class T>
[[nodiscard]] bool divides_to_the_ceiling(T dividend, T divisor) noexcept {
    if (divisor == T{0} || is_minimum_by_minus_one(dividend, divisor)) return true;
    T const quotient = ::fixy::div_ceil(opaque(dividend), opaque(divisor));
    return is_ceiling(dividend, divisor, quotient);
}

// The least multiple of alignment that is not less than value, in 128 bits,
// or a value past the maximum of T when no multiple fits.
template <class T>
[[nodiscard]] Signed128 least_multiple(T value, T alignment) noexcept {
    Signed128 const step = alignment;
    Signed128 const quotient = (static_cast<Signed128>(value) + step - 1) / step;
    return quotient * step;
}

// True when align_up gives the least multiple, or no value when the
// alignment is no power of two or the multiple is past the maximum.
template <class T>
[[nodiscard]] bool aligns_up(T value, T alignment) noexcept {
    ::fixy::Option<T> const aligned = ::fixy::align_up(opaque(value), opaque(alignment));
    bool const is_power = alignment != T{0} && (alignment & static_cast<T>(alignment - T{1})) == T{0};
    if (!is_power) return aligned.is_none();
    Signed128 const multiple = least_multiple(value, alignment);
    if (multiple > static_cast<Signed128>(::fixy::max_of<T>)) return aligned.is_none();
    return holds(aligned, static_cast<T>(multiple));
}

// True when ilog2 gives the k with 2^k <= value < 2^(k+1), or no value for 0.
template <class T>
[[nodiscard]] bool gives_the_logarithm(T value) noexcept {
    ::fixy::Option<int> logarithm = ::fixy::ilog2(opaque(value));
    if (value == T{0}) return logarithm.is_none();
    int const exponent = static_cast<::fixy::Option<int>&&>(logarithm).value_or(-1);
    if (exponent < 0 || exponent >= ::fixy::bits_of<T>) return false;
    Signed128 const power = Signed128{1} << exponent;
    return power <= static_cast<Signed128>(value) && static_cast<Signed128>(value) < power * 2;
}

// The values at the edges of a type: the limits, zero, one, minus one, the
// neighbours of each, and the powers of two near the middle.
template <class T>
[[nodiscard]] T edge_value(int position) noexcept {
    switch (position) {
        case 0:
            return ::fixy::min_of<T>;
        case 1:
            return static_cast<T>(::fixy::min_of<T> + 1);
        case 2:
            return ::fixy::max_of<T>;
        case 3:
            return static_cast<T>(::fixy::max_of<T> - 1);
        case 4:
            return T{0};
        case 5:
            return T{1};
        case 6:
            return static_cast<T>(-1);
        case 7:
            return static_cast<T>(T{2});
        case 8:
            return static_cast<T>(::fixy::max_of<T> / 2);
        default:
            return static_cast<T>(::fixy::max_of<T> / 2 + 1);
    }
}

inline constexpr int edge_count = 10;

template <class T>
void check_edges(::fixy::TestRunnerCtx const& test) {
    for (int first = 0; first < edge_count; ++first) {
        for (int second = 0; second < edge_count; ++second) {
            CRUCIBLE_TEST_ASSERT(test, divides_to_the_ceiling(edge_value<T>(first), edge_value<T>(second)));
            if constexpr (std::is_unsigned_v<T>) {
                CRUCIBLE_TEST_ASSERT(test, aligns_up(edge_value<T>(first), edge_value<T>(second)));
            }
        }
        if constexpr (std::is_unsigned_v<T>) {
            CRUCIBLE_TEST_ASSERT(test, gives_the_logarithm(edge_value<T>(first)));
            for (int power = 0; power < ::fixy::bits_of<T>; ++power) {
                auto const alignment = static_cast<T>(T{1} << power);
                CRUCIBLE_TEST_ASSERT(test, aligns_up(edge_value<T>(first), alignment));
                CRUCIBLE_TEST_ASSERT(test, gives_the_logarithm(alignment));
                CRUCIBLE_TEST_ASSERT(test, gives_the_logarithm(static_cast<T>(alignment - T{1})));
            }
        }
    }
}

// The property: the three definitions hold on a dividend and a divisor of
// each magnitude, which reach the small values and the small divisors, and
// on an alignment of each power of two.
template <class T>
void check_draws(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan, ::fixy::TextView name) {
    property(test, plan, name, RunCount{20000}, [](Draw& draw) noexcept {
        T const dividend = draw.magnitude<T>();
        T const divisor = draw.magnitude<T>();
        if constexpr (std::is_unsigned_v<T>) {
            T const alignment = T{1} << draw.integer<int>(0, ::fixy::bits_of<T> - 1);
            return divides_to_the_ceiling(dividend, divisor) && aligns_up(dividend, alignment)
                && aligns_up(dividend, divisor) && gives_the_logarithm(dividend);
        } else {
            return divides_to_the_ceiling(dividend, divisor);
        }
    });
}

void test_each_pair_of_bytes(::fixy::TestRunnerCtx const& test) {
    for (int left = 0; left < 256; ++left) {
        CRUCIBLE_TEST_ASSERT(test, gives_the_logarithm(static_cast<std::uint8_t>(left)));
        for (int right = 0; right < 256; ++right) {
            CRUCIBLE_TEST_ASSERT(
                test, divides_to_the_ceiling(static_cast<std::uint8_t>(left), static_cast<std::uint8_t>(right)));
            CRUCIBLE_TEST_ASSERT(
                test, divides_to_the_ceiling(static_cast<std::int8_t>(left), static_cast<std::int8_t>(right)));
            CRUCIBLE_TEST_ASSERT(test, aligns_up(static_cast<std::uint8_t>(left), static_cast<std::uint8_t>(right)));
        }
    }
    for (int value = 0; value < 65536; ++value) {
        CRUCIBLE_TEST_ASSERT(test, gives_the_logarithm(static_cast<std::uint16_t>(value)));
    }
}

void test_edges_and_draws_of_each_width(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    check_edges<std::int16_t>(test);
    check_edges<std::uint16_t>(test);
    check_edges<std::int32_t>(test);
    check_edges<std::uint32_t>(test);
    check_edges<std::int64_t>(test);
    check_edges<std::uint64_t>(test);
    check_draws<std::int32_t>(test, plan, "div_ceil holds its definition on int32");
    check_draws<std::uint32_t>(test, plan, "div_ceil, align_up and ilog2 hold their definitions on uint32");
    check_draws<std::int64_t>(test, plan, "div_ceil holds its definition on int64");
    check_draws<std::uint64_t>(test, plan, "div_ceil, align_up and ilog2 hold their definitions on uint64");
}

// The sum (a + b - 1) of the usual ceiling wraps near the maximum.  div_ceil
// and align_up compute no such sum.
void test_no_wrap_near_the_maximum(::fixy::TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, ::fixy::div_ceil(opaque(::fixy::max_of<std::uint64_t>), std::uint64_t{2})
                                   == (std::uint64_t{1} << 63));
    CRUCIBLE_TEST_ASSERT(test, ::fixy::div_ceil(opaque(::fixy::max_of<std::int64_t>), std::int64_t{2})
                                   == (std::int64_t{1} << 62));
    CRUCIBLE_TEST_ASSERT(test, ::fixy::div_ceil(opaque(::fixy::min_of<std::int64_t>), std::int64_t{1})
                                   == ::fixy::min_of<std::int64_t>);
    CRUCIBLE_TEST_ASSERT(test, ::fixy::align_up(opaque(::fixy::max_of<std::uint64_t>), std::uint64_t{2}).is_none());
    CRUCIBLE_TEST_ASSERT(test, holds(::fixy::align_up(opaque(::fixy::max_of<std::uint64_t>), std::uint64_t{1}),
                                     ::fixy::max_of<std::uint64_t>));
}

void divide_by_zero() noexcept { static_cast<void>(::fixy::div_ceil(opaque(7), 0)); }

void divide_unsigned_by_zero() noexcept {
    static_cast<void>(::fixy::div_ceil(opaque(std::uint64_t{0}), std::uint64_t{0}));
}

void divide_minimum_by_minus_one() noexcept {
    static_cast<void>(::fixy::div_ceil(opaque(::fixy::min_of<std::int64_t>), std::int64_t{-1}));
}

void divide_byte_minimum_by_minus_one() noexcept {
    static_cast<void>(::fixy::div_ceil(opaque(::fixy::min_of<std::int8_t>), std::int8_t{-1}));
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    test_each_pair_of_bytes(test);
    test_edges_and_draws_of_each_width(test, plan);
    test_no_wrap_near_the_maximum(test);

    ::fixy::TextView const zero_divisor{"div_ceil got the divisor 0, which gives no quotient"};
    ::fixy::TextView const minimum_by_minus_one{
        "div_ceil got the minimum by -1, whose quotient the type does not hold"};
    expect_dies(test, divide_by_zero, zero_divisor);
    expect_dies(test, divide_unsigned_by_zero, zero_divisor);
    expect_dies(test, divide_minimum_by_minus_one, minimum_by_minus_one);
    expect_dies(test, divide_byte_minimum_by_minus_one, minimum_by_minus_one);
    ::fixy::check::pass(test,
                        "div_ceil, align_up and ilog2 hold their definitions, and each refusal ends the process\n");
    return 0;
}
