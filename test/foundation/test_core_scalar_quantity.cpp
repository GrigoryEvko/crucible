// Tests of foundation/core/Quantity.h at run time.  Each conversion between
// the time units is compared with a model in 64-bit arithmetic, over the
// values of 32 bits of each sign of a property (fixy/check/Property.h),
// which shrinks a failure to a small value, and over the limits.  A conversion to a
// finer unit and back gives the number again.  The arithmetic of two
// quantities and of a quantity and a plain number agrees with the
// arithmetic of their numbers, and keeps the unit or gives the product or
// the quotient of the units.  Each operation of the float set and
// round_to_float is one IEEE operation on the numbers, bit for bit, with the
// canonical quiet NaN.

#include <foundation/core/Array.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Scalar.h>

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>
#include <foundation/Platform.h>

#include "property_main.h"

#include <compare>
#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace unit = ::foundation::core::unit;
using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using Test = ::fixy::TestRunnerCtx;

template <class T>
[[gnu::noipa, nodiscard]] T opaque(T value) noexcept {
    return value;
}

// The number of a converted quantity, or the marker when it has none.
template <class UnitTag, class Rep>
[[nodiscard]] std::int64_t number_of(core::Option<core::Quantity<UnitTag, Rep>> converted, std::int64_t marker) {
    return converted.match([](core::Quantity<UnitTag, Rep> quantity) { return std::int64_t{quantity.raw()}; },
                           [marker] { return marker; });
}

// The number of a checked integer operation, or the marker.
[[nodiscard]] std::int64_t number_or(core::Option<std::int32_t> result, std::int64_t marker) {
    return result.match([](std::int32_t value) { return std::int64_t{value}; }, [marker] { return marker; });
}

// The number of nanoseconds in one unit of time: 1000^power.
template <class UnitTag>
[[nodiscard]] constexpr std::int64_t nanoseconds_in() noexcept {
    std::int64_t ratio = 1;
    for (int step = 0; step < UnitTag::scale.power; ++step)
        ratio *= 1000;
    return ratio;
}

// The model: the number of From in To, or the marker when it overflows Rep
// or is no whole number of To.
template <class To, class From, class Rep>
[[nodiscard]] std::int64_t model_convert(Rep value, std::int64_t marker) noexcept {
    auto const number = static_cast<std::int64_t>(value);
    constexpr std::int64_t from_ratio = nanoseconds_in<From>();
    constexpr std::int64_t to_ratio = nanoseconds_in<To>();
    std::int64_t result = 0;
    if (from_ratio >= to_ratio) {
        result = number * (from_ratio / to_ratio);
    } else {
        auto const divisor = to_ratio / from_ratio;
        if (number % divisor != 0) return marker;
        result = number / divisor;
    }
    if (result < static_cast<std::int64_t>(core::min_of<Rep>)
        || result > static_cast<std::int64_t>(core::max_of<Rep>)) {
        return marker;
    }
    return result;
}

// True when the conversion of value from From to To agrees with the model.
template <class To, class From, class Rep>
[[nodiscard]] bool converts(Rep value) noexcept {
    // A value that no Rep of 32 bits holds marks the empty result.
    constexpr std::int64_t marker = std::int64_t{1} << 40;
    core::Quantity<From, Rep> const quantity{opaque(value)};
    return number_of(core::convert<To>(quantity), marker) == model_convert<To, From>(value, marker);
}

template <class Rep>
[[nodiscard]] bool converts_each_time_pair(Rep value) noexcept {
    return converts<unit::Nanosecond, unit::Second>(value) && converts<unit::Nanosecond, unit::Millisecond>(value)
        && converts<unit::Microsecond, unit::Millisecond>(value) && converts<unit::Second, unit::Nanosecond>(value)
        && converts<unit::Second, unit::Millisecond>(value) && converts<unit::Millisecond, unit::Microsecond>(value)
        && converts<unit::Second, unit::Second>(value);
}

// The property: the conversions of a number of each magnitude, which reaches
// the small numbers, and of a whole number of milliseconds agree with the
// model.
void test_convert_agrees_with_the_model(Test const& test, PropertyPlan const& plan) {
    property(test, plan, "a conversion of time agrees with the model", RunCount{100000}, [](Draw& draw) noexcept {
        std::int32_t const signed_number = draw.magnitude<std::int32_t>();
        std::uint32_t const unsigned_number = draw.magnitude<std::uint32_t>();
        // 2047 * 10^6 is less than the maximum of std::int32_t.
        std::int32_t const whole_milliseconds = draw.integer<std::int32_t>(-2047, 2047) * 1000000;
        return converts_each_time_pair(signed_number) && converts_each_time_pair(unsigned_number)
            && converts_each_time_pair(whole_milliseconds);
    });
    core::FixedArray<std::int32_t, 6> const edges{
        core::min_of<std::int32_t>, core::max_of<std::int32_t>, std::int32_t{0}, std::int32_t{-1}, std::int32_t{2},
        std::int32_t{-2000000000}};
    for (std::int32_t const edge : edges) {
        CRUCIBLE_FATAL_INVARIANT(converts_each_time_pair(edge));
    }
    CRUCIBLE_FATAL_INVARIANT(converts_each_time_pair(core::max_of<std::uint32_t>));
    CRUCIBLE_FATAL_INVARIANT(converts_each_time_pair(std::uint32_t{4}));
}

// A conversion to a finer unit and back gives the number again.  A number
// of seconds below 2^29 fits as nanoseconds.
void test_convert_round_trips(Test const& test, PropertyPlan const& plan) {
    using Seconds = core::Quantity<unit::Second, std::int64_t>;
    using Nanoseconds = core::Quantity<unit::Nanosecond, std::int64_t>;
    property(test, plan, "seconds round trip through nanoseconds", RunCount{100000}, [](Draw& draw) noexcept {
        constexpr std::int64_t bound = std::int64_t{1} << 29;
        Seconds const seconds{opaque(draw.integer<std::int64_t>(-bound, bound - 1))};
        return core::convert<unit::Nanosecond>(seconds).match(
            [&seconds](Nanoseconds nanoseconds) {
                return core::convert<unit::Second>(nanoseconds)
                    .match([&seconds](Seconds back) { return back == seconds; }, [] { return false; });
            },
            [] { return false; });
    });
}

// True when the arithmetic of two quantities is the arithmetic of their
// numbers.
[[nodiscard]] bool keeps_the_unit(std::int32_t left, std::int32_t right) noexcept {
    using Elements = core::Quantity<unit::Element, std::int32_t>;
    Elements const first{opaque(left)};
    Elements const second{opaque(right)};
    constexpr std::int64_t marker = std::int64_t{1} << 40;
    return number_of(core::checked_add(first, second), marker) == number_or(core::checked_add(left, right), marker)
        && number_of(core::checked_mul(first, right), marker) == number_or(core::checked_mul(left, right), marker)
        && core::wrapping_sub(first, second).raw() == core::wrapping_sub(left, right)
        && core::saturating_add(first, second).raw() == core::saturating_add(left, right)
        && core::saturating_mul(first, right).raw() == core::saturating_mul(left, right)
        && std::is_lt(first <=> second) == (left < right) && (first == second) == (left == right);
}

// The arithmetic of quantities is the arithmetic of their numbers.
void test_arithmetic_keeps_the_unit(Test const& test, PropertyPlan const& plan) {
    property(test, plan, "the arithmetic of quantities keeps the unit", RunCount{100000}, [](Draw& draw) noexcept {
        std::int32_t const left = draw.integer<std::int32_t>(core::min_of<std::int32_t>, core::max_of<std::int32_t>);
        std::int32_t const right = draw.integer<std::int32_t>(core::min_of<std::int32_t>, core::max_of<std::int32_t>);
        return keeps_the_unit(left, right);
    });
    using Bytes = core::Quantity<unit::Byte, std::uint64_t>;
    CRUCIBLE_FATAL_INVARIANT(core::checked_div(Bytes{opaque(std::uint64_t{9})}, 0).is_none());
    CRUCIBLE_FATAL_INVARIANT(core::checked_div(Bytes{opaque(std::uint64_t{9})}, 2).expect("a divisor of 2").raw() == 4);
}

// The product and the quotient of two integer quantities agree with the
// arithmetic of their numbers.
void test_products_of_two_quantities(Test const& test, PropertyPlan const& plan) {
    using Rate = core::Quantity<unit::BytePerSecond, std::int32_t>;
    using Seconds = core::Quantity<unit::Second, std::int32_t>;
    using Bytes = core::Quantity<unit::Byte, std::int32_t>;
    constexpr std::int64_t marker = std::int64_t{1} << 40;
    property(test, plan, "the product and the quotient of two quantities", RunCount{100000}, [](Draw& draw) noexcept {
        std::int32_t const left = draw.integer<std::int32_t>(core::min_of<std::int32_t>, core::max_of<std::int32_t>);
        // A right operand of each magnitude reaches the small divisors and 0.
        std::int32_t const right = draw.magnitude<std::int32_t>();
        Rate const rate{opaque(left)};
        Bytes const bytes{opaque(left)};
        Seconds const seconds{opaque(right)};
        return number_of(core::checked_mul(rate, seconds), marker) == number_or(core::checked_mul(left, right), marker)
            && core::wrapping_mul(rate, seconds).raw() == core::wrapping_mul(left, right)
            && core::saturating_mul(rate, seconds).raw() == core::saturating_mul(left, right)
            && number_of(core::checked_div(bytes, seconds), marker)
                   == number_or(core::checked_div(left, right), marker);
    });
    Bytes const lowest{opaque(core::min_of<std::int32_t>)};
    CRUCIBLE_FATAL_INVARIANT(core::checked_div(lowest, Seconds{opaque(std::int32_t{-1})}).is_none());
    CRUCIBLE_FATAL_INVARIANT(core::checked_div(lowest, Seconds{opaque(std::int32_t{0})}).is_none());
}

// The bytes of a count of elements agree with the checked product of the two
// numbers, and an overflow gives no value.
void test_bytes_of_a_count(Test const& test, PropertyPlan const& plan) {
    property(test, plan, "the bytes of a count of elements", RunCount{100000}, [](Draw& draw) noexcept {
        std::uint64_t const count = draw.magnitude<std::uint64_t>();
        std::uint64_t const per_element = draw.magnitude<std::uint64_t>();
        core::Option<core::ByteCount> const bytes =
            core::bytes_of(core::ElementCount{opaque(count)}, core::ByteCount{opaque(per_element)});
        core::Option<std::uint64_t> const product = core::checked_mul(count, per_element);
        return bytes.is_some() == product.is_some()
            && bytes.is_none_or([&product](core::ByteCount const& total) noexcept {
                   return product.is_some_and(
                       [&total](std::uint64_t const& number) noexcept { return total.raw() == number; });
               });
    });
    CRUCIBLE_FATAL_INVARIANT(core::bytes_of(core::ElementCount{opaque(std::uint64_t{1} << 33)},
                                            core::ByteCount{opaque(std::uint64_t{1} << 31)})
                                 .is_none());
    CRUCIBLE_FATAL_INVARIANT(
        core::bytes_of(core::ElementCount{opaque(std::uint64_t{0})}, core::ByteCount{opaque(~std::uint64_t{0})})
            .expect("zero elements take zero bytes")
            .raw()
        == 0);
}

[[nodiscard]] std::uint64_t bits_of_number(double value) noexcept { return core::bit_cast<std::uint64_t>(value); }

// The bits that one IEEE operation gives, with the canonical quiet NaN.
[[nodiscard]] std::uint64_t canonical_bits(double value) noexcept {
    return bits_of_number(core::fp::canonicalize_nan(value));
}

// Each operation of the float set is one IEEE operation on the numbers, bit
// for bit, and a NaN result is the canonical quiet NaN.  The draws are bit
// patterns, so they reach each NaN payload, each infinity and the
// subnormal numbers.
void test_float_set_is_one_operation(Test const& test, PropertyPlan const& plan) {
    using Bytes = core::Quantity<unit::Byte, double>;
    using Rate = core::Quantity<unit::BytePerSecond, double>;
    using Seconds = core::Quantity<unit::Second, double>;
    using Nanoseconds = core::Quantity<unit::Nanosecond, double>;
    property(
        test, plan, "each operation of the float set is one IEEE operation", RunCount{100000}, [](Draw& draw) noexcept {
            double const left = opaque(core::bit_cast<double>(draw.word()));
            double const right = opaque(core::bit_cast<double>(draw.word()));
            Bytes const bytes{left};
            Bytes const other{right};
            return bits_of_number(core::add(bytes, other).raw()) == canonical_bits(left + right)
                && bits_of_number(core::subtract(bytes, other).raw()) == canonical_bits(left - right)
                && bits_of_number(core::multiply(bytes, right).raw()) == canonical_bits(left * right)
                && bits_of_number(core::divide(bytes, right).raw()) == canonical_bits(left / right)
                && bits_of_number(core::multiply(Rate{left}, Seconds{right}).raw()) == canonical_bits(left * right)
                && bits_of_number(core::divide(bytes, Rate{right}).raw()) == canonical_bits(left / right)
                && bits_of_number(core::convert<unit::Second>(Seconds{left}).raw()) == canonical_bits(left)
                && bits_of_number(core::convert<unit::Nanosecond>(Seconds{left}).raw()) == canonical_bits(left * 1e9)
                && bits_of_number(core::convert<unit::Microsecond>(Nanoseconds{left}).raw())
                       == canonical_bits(left / 1e3);
        });
    // A NaN of a negative sign and a payload, and the NaN of 0 / 0, give the
    // canonical quiet NaN.
    double const signed_payload = opaque(core::bit_cast<double>(std::uint64_t{0xFFF0000000000001}));
    std::uint64_t const canonical = bits_of_number(core::quiet_nan_of<double>);
    CRUCIBLE_FATAL_INVARIANT(bits_of_number(core::add(Bytes{signed_payload}, Bytes{1.0}).raw()) == canonical);
    CRUCIBLE_FATAL_INVARIANT(bits_of_number(core::divide(Bytes{opaque(0.0)}, 0.0).raw()) == canonical);
    CRUCIBLE_FATAL_INVARIANT(bits_of_number(core::divide(Bytes{signed_payload}, opaque(-0.0)).raw()) == canonical);
    // A zero divisor gives the infinity with the sign of the quotient, with no
    // division: C++ leaves a division by zero undefined, and the strict
    // sanitizer refuses one.
    std::uint64_t const positive_infinity = bits_of_number(core::infinity_of<double>);
    std::uint64_t const negative_infinity = bits_of_number(-core::infinity_of<double>);
    CRUCIBLE_FATAL_INVARIANT(bits_of_number(core::divide(Bytes{opaque(2.5)}, opaque(0.0)).raw()) == positive_infinity);
    CRUCIBLE_FATAL_INVARIANT(bits_of_number(core::divide(Bytes{opaque(2.5)}, opaque(-0.0)).raw()) == negative_infinity);
    CRUCIBLE_FATAL_INVARIANT(bits_of_number(core::divide(Bytes{opaque(-2.5)}, Rate{opaque(0.0)}).raw())
                             == negative_infinity);
    CRUCIBLE_FATAL_INVARIANT(bits_of_number(core::divide(Bytes{opaque(-2.5)}, Rate{opaque(-0.0)}).raw())
                             == positive_infinity);
    CRUCIBLE_FATAL_INVARIANT(bits_of_number(core::convert<unit::Nanosecond>(Seconds{signed_payload}).raw())
                             == canonical);
}

// round_to_float is one IEEE conversion of the number.
void test_round_to_float_is_one_conversion(Test const& test, PropertyPlan const& plan) {
    property(test, plan, "round_to_float is one conversion", RunCount{100000}, [](Draw& draw) noexcept {
        std::uint64_t const wide = opaque(draw.magnitude<std::uint64_t>());
        core::Quantity<unit::Flop, std::uint64_t> const flops{wide};
        return bits_of_number(core::round_to_float<double>(flops).raw()) == bits_of_number(static_cast<double>(wide));
    });
}

}  // namespace

int crucible::test::run_properties(Test const& test, PropertyPlan const& plan) {
    test_convert_agrees_with_the_model(test, plan);
    test_convert_round_trips(test, plan);
    test_bytes_of_a_count(test, plan);
    test_arithmetic_keeps_the_unit(test, plan);
    test_products_of_two_quantities(test, plan);
    test_float_set_is_one_operation(test, plan);
    test_round_to_float_is_one_conversion(test, plan);
    return 0;
}
