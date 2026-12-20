// Tests of foundation/core/Arithmetic.h at run time.  Each operation is
// compared with a model in a 128-bit integer: over each pair of 8-bit
// values, over each pair of the edge values of each width, and over the
// pairs of a property of each width (fixy/check/Property.h), which shrinks a
// failure to a small pair.  The checked form has a value exactly when the exact
// result fits, the wrapping form is the exact result modulo 2^bits, and the
// saturating form is the exact result clamped to the limits.  A zero divisor
// of saturating_div ends the process.  checked_mul_div agrees with a long
// division of the exact product, and mul_div_floor ends the process for a
// zero divisor and for a quotient past the type.  divide_wide agrees with the
// division of unsigned __int128 over the edges and a drawn sweep, and it ends
// the process for a high half at or past the divisor.  midpoint is the floor of
// the exact mean in each order of its operands.  A strict form and
// Strict<T> give the exact result where it fits, and each other input ends
// the process with the operands in the report.

#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Bits.h>

#include <foundation/Platform.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/effects/Effect.h>

#include "property_main.h"

#include <cstdint>
#include <type_traits>

namespace {

namespace core = ::foundation::core;
using core::Option;
using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using Test = ::fixy::TestRunnerCtx;

__extension__ using Signed128 = __int128;
__extension__ using Unsigned128 = unsigned __int128;

// The value, through a call that the optimizer cannot read, so each
// operation runs at run time.
template <class T>
[[gnu::noipa, nodiscard]] T opaque(T value) noexcept {
    return value;
}

template <class T>
[[nodiscard]] bool holds(Option<T> result, T expected) noexcept {
    return result.is_some() && static_cast<Option<T>&&>(result).value_or(T{0}) == expected;
}

template <class T>
[[nodiscard]] constexpr bool fits(Signed128 exact) noexcept {
    return exact >= static_cast<Signed128>(core::min_of<T>) && exact <= static_cast<Signed128>(core::max_of<T>);
}

template <class T>
[[nodiscard]] constexpr T clamp_to(Signed128 exact) noexcept {
    if (exact < static_cast<Signed128>(core::min_of<T>)) return core::min_of<T>;
    if (exact > static_cast<Signed128>(core::max_of<T>)) return core::max_of<T>;
    return static_cast<T>(exact);
}

// The exact value modulo 2^bits, as a T.
template <class T>
[[nodiscard]] constexpr T modulo(Unsigned128 exact) noexcept {
    return static_cast<T>(static_cast<std::make_unsigned_t<T>>(exact));
}

// The exact sum, difference and product, and their wrapped values.  A
// product of two 64-bit values can need 128 bits, so its model is the
// product of the magnitudes with the sign apart.
template <class T>
struct Exact final {
    Signed128 value = 0;
    bool fits_model = true;
};

// The sign of a value.  An unsigned type is never negative, and the compare
// of an unsigned value with zero is a warning of -Wtype-limits.
template <class T>
[[nodiscard]] constexpr bool is_negative(T value) noexcept {
    if constexpr (std::is_signed_v<T>) {
        return value < T{0};
    } else {
        return false;
    }
}

// The magnitude of a value in 128 bits, for each value.
template <class T>
[[nodiscard]] constexpr Unsigned128 magnitude_of(T value) noexcept {
    Signed128 const wide = static_cast<Signed128>(value);
    return static_cast<Unsigned128>(wide < 0 ? -wide : wide);
}

template <class T>
[[nodiscard]] constexpr Exact<T> exact_product(T left, T right) noexcept {
    bool const negative = is_negative(left) != is_negative(right);
    Unsigned128 const magnitude = magnitude_of(left) * magnitude_of(right);
    if (magnitude > (Unsigned128{1} << 126)) return Exact<T>{0, false};
    Signed128 const signed_magnitude = static_cast<Signed128>(magnitude);
    return Exact<T>{negative ? -signed_magnitude : signed_magnitude, true};
}

// True when each operation of the header on one pair agrees with the model.
template <class T>
[[nodiscard]] bool agrees_on_pair(T left, T right) noexcept {
    T const a = opaque(left);
    T const b = opaque(right);
    Signed128 const sum = static_cast<Signed128>(a) + static_cast<Signed128>(b);
    Signed128 const difference = static_cast<Signed128>(a) - static_cast<Signed128>(b);
    Exact<T> const product = exact_product(a, b);

    if (core::checked_add(a, b).is_some() != fits<T>(sum)) return false;
    if (fits<T>(sum) && !holds(core::checked_add(a, b), static_cast<T>(sum))) return false;
    if (core::wrapping_add(a, b) != modulo<T>(static_cast<Unsigned128>(sum))) return false;
    if (core::saturating_add(a, b) != clamp_to<T>(sum)) return false;

    if (core::checked_sub(a, b).is_some() != fits<T>(difference)) return false;
    if (fits<T>(difference) && !holds(core::checked_sub(a, b), static_cast<T>(difference))) return false;
    if (core::wrapping_sub(a, b) != modulo<T>(static_cast<Unsigned128>(difference))) return false;
    if (core::saturating_sub(a, b) != clamp_to<T>(difference)) return false;

    bool const product_fits = product.fits_model && fits<T>(product.value);
    if (core::checked_mul(a, b).is_some() != product_fits) return false;
    if (product_fits && !holds(core::checked_mul(a, b), static_cast<T>(product.value))) return false;
    Unsigned128 const wide_product =
        static_cast<Unsigned128>(static_cast<Signed128>(a)) * static_cast<Unsigned128>(static_cast<Signed128>(b));
    if (core::wrapping_mul(a, b) != modulo<T>(wide_product)) return false;
    T const saturated = product.fits_model ? clamp_to<T>(product.value)
                                           : (is_negative(a) != is_negative(b) ? core::min_of<T> : core::max_of<T>);
    if (core::saturating_mul(a, b) != saturated) return false;

    // A strict form gives the exact result where it fits, and Strict<T> is
    // the strict form.  The death tests below end each other pair.
    core::Strict<T> const strict_a{a};
    core::Strict<T> const strict_b{b};
    if (fits<T>(sum)) {
        if (core::strict_add(a, b) != static_cast<T>(sum)) return false;
        if ((strict_a + strict_b).raw() != static_cast<T>(sum)) return false;
    }
    if (fits<T>(difference)) {
        if (core::strict_sub(a, b) != static_cast<T>(difference)) return false;
        if ((strict_a - strict_b).raw() != static_cast<T>(difference)) return false;
    }
    if (product_fits) {
        if (core::strict_mul(a, b) != static_cast<T>(product.value)) return false;
        if ((strict_a * strict_b).raw() != static_cast<T>(product.value)) return false;
    }

    if (b == T{0}) {
        if (core::checked_div(a, b).is_some() || core::checked_rem(a, b).is_some()) return false;
    } else {
        Signed128 const quotient = static_cast<Signed128>(a) / static_cast<Signed128>(b);
        Signed128 const remainder = static_cast<Signed128>(a) % static_cast<Signed128>(b);
        if (core::checked_div(a, b).is_some() != fits<T>(quotient)) return false;
        if (fits<T>(quotient) && !holds(core::checked_div(a, b), static_cast<T>(quotient))) return false;
        if (!holds(core::checked_rem(a, b), static_cast<T>(remainder))) return false;
        if (core::saturating_div(a, b) != clamp_to<T>(quotient)) return false;
        if (core::strict_rem(a, b) != static_cast<T>(remainder)) return false;
        if ((strict_a % strict_b).raw() != static_cast<T>(remainder)) return false;
        if (fits<T>(quotient)) {
            if (core::strict_div(a, b) != static_cast<T>(quotient)) return false;
            if ((strict_a / strict_b).raw() != static_cast<T>(quotient)) return false;
        }
    }

    // gcd divides the two operands, and no larger value divides the two.
    Unsigned128 const divisor = core::gcd(a, b);
    Unsigned128 const left_magnitude = magnitude_of(a);
    Unsigned128 const right_magnitude = magnitude_of(b);
    if (divisor == 0) {
        if (left_magnitude != 0 || right_magnitude != 0) return false;
    } else {
        if (left_magnitude % divisor != 0 || right_magnitude % divisor != 0) return false;
        Unsigned128 const left_rest = left_magnitude / divisor;
        Unsigned128 const right_rest = right_magnitude / divisor;
        if (!(core::gcd(opaque(static_cast<std::uint64_t>(left_rest)), static_cast<std::uint64_t>(right_rest)) == 1u
              || left_rest == 0 || right_rest == 0)) {
            return false;
        }
    }

    // midpoint is the floor of the exact mean, and the two orders give one
    // result.
    Signed128 const mean = sum >= 0 ? sum / 2 : -((-sum + 1) / 2);
    return core::midpoint(a, b) == static_cast<T>(mean) && core::midpoint(b, a) == static_cast<T>(mean);
}

// True when the negation and the shifts of one value agree with the model.
template <class T>
[[nodiscard]] bool agrees_on_value(T input) noexcept {
    T const value = opaque(input);
    Signed128 const negation = -static_cast<Signed128>(value);
    if (core::checked_neg(value).is_some() != fits<T>(negation)) return false;
    if (fits<T>(negation) && !holds(core::checked_neg(value), static_cast<T>(negation))) return false;
    if (core::wrapping_neg(value) != modulo<T>(static_cast<Unsigned128>(negation))) return false;
    if constexpr (std::is_signed_v<T>) {
        Signed128 const absolute = value < T{0} ? negation : static_cast<Signed128>(value);
        if (core::checked_abs(value).is_some() != fits<T>(absolute)) return false;
        if (fits<T>(absolute) && !holds(core::checked_abs(value), static_cast<T>(absolute))) return false;
    }
    for (int count = -2; count < core::bits_of<T> + 2; ++count) {
        bool const in_range = count >= 0 && count < core::bits_of<T>;
        int const step = static_cast<int>(static_cast<unsigned>(count) & static_cast<unsigned>(core::bits_of<T> - 1));
        Signed128 const scaled = in_range ? static_cast<Signed128>(value) * (Signed128{1} << count) : 0;
        if (core::checked_shl(value, count).is_some() != (in_range && fits<T>(scaled))) return false;
        if (in_range && fits<T>(scaled) && !holds(core::checked_shl(value, count), static_cast<T>(scaled))) {
            return false;
        }
        if (core::checked_shr(value, count).is_some() != in_range) return false;
        // The right shift is the floor of the quotient by 2^n.
        Signed128 const power = Signed128{1} << step;
        Signed128 const floored = static_cast<Signed128>(value) >= 0
                                    ? static_cast<Signed128>(value) / power
                                    : -((-static_cast<Signed128>(value) + power - 1) / power);
        if (in_range && !holds(core::checked_shr(value, count), static_cast<T>(floored))) return false;
        if (in_range && fits<T>(scaled)) {
            if (core::strict_shl(value, count) != static_cast<T>(scaled)) return false;
            if ((core::Strict<T>{value} << count).raw() != static_cast<T>(scaled)) return false;
        }
        if (in_range) {
            if (core::strict_shr(value, count) != static_cast<T>(floored)) return false;
            if ((core::Strict<T>{value} >> count).raw() != static_cast<T>(floored)) return false;
        }
        if (core::wrapping_shr(value, count) != static_cast<T>(floored)) return false;
        Unsigned128 const shifted = static_cast<Unsigned128>(static_cast<Signed128>(value)) << step;
        if (core::wrapping_shl(value, count) != modulo<T>(shifted)) return false;
    }
    return true;
}

// The values at the edges of a type: the limits, zero, one, minus one and
// their neighbours, and the powers of two near the middle.
template <class T>
[[nodiscard]] T edge_value(int position) noexcept {
    switch (position) {
        case 0:
            return core::min_of<T>;
        case 1:
            return static_cast<T>(core::min_of<T> + 1);
        case 2:
            return core::max_of<T>;
        case 3:
            return static_cast<T>(core::max_of<T> - 1);
        case 4:
            return T{0};
        case 5:
            return T{1};
        case 6:
            return static_cast<T>(-1);
        case 7:
            return static_cast<T>(T{1} << (core::bits_of<T> / 2));
        case 8:
            return static_cast<T>(core::max_of<T> / 2);
        default:
            return static_cast<T>(core::max_of<T> / 2 + 1);
    }
}

inline constexpr int edge_count = 10;

template <class T>
void check_edges() {
    for (int first = 0; first < edge_count; ++first) {
        CRUCIBLE_FATAL_INVARIANT(agrees_on_value(edge_value<T>(first)));
        for (int second = 0; second < edge_count; ++second) {
            CRUCIBLE_FATAL_INVARIANT(agrees_on_pair(edge_value<T>(first), edge_value<T>(second)));
        }
    }
}

// The property: each operation agrees with the model on a pair of each
// magnitude, and on a pair with a right operand below 64, which reaches the
// small divisors and the shifts.
template <class T>
void check_draws(Test const& test, PropertyPlan const& plan, core::TextView name) {
    property(test, plan, name, RunCount{20000}, [](Draw& draw) noexcept {
        T const left = draw.magnitude<T>();
        T const right = draw.magnitude<T>();
        T const small = draw.integer<T>(T{0}, T{63});
        return agrees_on_pair(left, right) && agrees_on_pair(left, small) && agrees_on_value(left);
    });
}

void test_each_pair_of_bytes() {
    for (int left = 0; left < 256; ++left) {
        CRUCIBLE_FATAL_INVARIANT(agrees_on_value(static_cast<std::uint8_t>(left)));
        CRUCIBLE_FATAL_INVARIANT(agrees_on_value(static_cast<std::int8_t>(left)));
        for (int right = 0; right < 256; ++right) {
            CRUCIBLE_FATAL_INVARIANT(agrees_on_pair(static_cast<std::uint8_t>(left), static_cast<std::uint8_t>(right)));
            CRUCIBLE_FATAL_INVARIANT(agrees_on_pair(static_cast<std::int8_t>(left), static_cast<std::int8_t>(right)));
        }
    }
}

void test_edges_of_each_width() {
    check_edges<std::int16_t>();
    check_edges<std::uint16_t>();
    check_edges<std::int32_t>();
    check_edges<std::uint32_t>();
    check_edges<std::int64_t>();
    check_edges<std::uint64_t>();
    check_edges<long long>();
    check_edges<unsigned long long>();
}

void test_drawn_pairs_of_each_width(Test const& test, PropertyPlan const& plan) {
    check_draws<std::int16_t>(test, plan, "the operations of int16 agree with the model");
    check_draws<std::uint16_t>(test, plan, "the operations of uint16 agree with the model");
    check_draws<std::int32_t>(test, plan, "the operations of int32 agree with the model");
    check_draws<std::uint32_t>(test, plan, "the operations of uint32 agree with the model");
    check_draws<std::int64_t>(test, plan, "the operations of int64 agree with the model");
    check_draws<std::uint64_t>(test, plan, "the operations of uint64 agree with the model");
}

// True when the widening product of two words is the 128-bit product, with
// the low half first.
template <class T>
[[nodiscard]] bool agrees_on_widening(T left, T right) noexcept {
    Unsigned128 const product = static_cast<Unsigned128>(opaque(left)) * static_cast<Unsigned128>(opaque(right));
    core::WideProduct<T> const halves = core::widening_mul(opaque(left), opaque(right));
    return halves.low == static_cast<T>(product) && halves.high == static_cast<T>(product >> core::bits_of<T>);
}

void test_widening_mul(Test const& test, PropertyPlan const& plan) {
    for (int left = 0; left < 256; ++left) {
        for (int right = 0; right < 256; ++right) {
            CRUCIBLE_FATAL_INVARIANT(
                agrees_on_widening(static_cast<std::uint8_t>(left), static_cast<std::uint8_t>(right)));
        }
    }
    property(test, plan, "the widening product is the 128-bit product", RunCount{100000}, [](Draw& draw) noexcept {
        std::uint64_t const left = draw.word();
        std::uint64_t const right = draw.word();
        std::uint32_t const half_left = draw.magnitude<std::uint32_t>();
        std::uint32_t const half_right = draw.magnitude<std::uint32_t>();
        std::uint16_t const short_left = draw.magnitude<std::uint16_t>();
        std::uint16_t const short_right = draw.magnitude<std::uint16_t>();
        return agrees_on_widening(left, right) && agrees_on_widening(half_left, half_right)
            && agrees_on_widening(short_left, short_right);
    });
    CRUCIBLE_FATAL_INVARIANT(agrees_on_widening(core::max_of<std::uint64_t>, core::max_of<std::uint64_t>));
    CRUCIBLE_FATAL_INVARIANT(agrees_on_widening(core::max_of<unsigned long long>, core::max_of<unsigned long long>));
}

// The floor of a * b / c of the exact product, or no value: the model takes
// the product in 128 bits and divides it one bit at a time, from the top
// bit, with no division of the compiler.  A quotient past T has no value.
// Complexity: 128 steps.
template <class T>
[[nodiscard]] Option<T> long_division(T left, T right, T divisor) noexcept {
    if (divisor == T{0}) return core::none;
    Unsigned128 const product = static_cast<Unsigned128>(left) * static_cast<Unsigned128>(right);
    Unsigned128 quotient = 0;
    Unsigned128 remainder = 0;
    for (int bit = 127; bit >= 0; --bit) {
        remainder = (remainder << 1) | ((product >> bit) & 1U);
        if (remainder >= divisor) {
            remainder -= divisor;
            quotient |= Unsigned128{1} << bit;
        }
    }
    if (quotient > static_cast<Unsigned128>(core::max_of<T>)) return core::none;
    return Option<T>::some(static_cast<T>(quotient));
}

// True when checked_mul_div and mul_div_floor agree with the long division.
template <class T>
[[nodiscard]] bool agrees_on_mul_div(T left, T right, T divisor) noexcept {
    Option<T> const expected = long_division(left, right, divisor);
    Option<T> const found = core::checked_mul_div(opaque(left), opaque(right), opaque(divisor));
    if (found.is_some() != expected.is_some()) return false;
    if (Option<T>{found}.value_or(T{0}) != Option<T>{expected}.value_or(T{0})) return false;
    return expected.is_none()
        || core::mul_div_floor(opaque(left), opaque(right), opaque(divisor)) == Option<T>{expected}.value_or(T{0});
}

// True when the quotient of a drawn product agrees with the long division.
// The left operand takes each value, and the right operand and the divisor
// take each magnitude, so small divisors and quotients past the type both
// occur.
template <class T>
[[nodiscard]] bool agrees_on_drawn_mul_div(Draw& draw) noexcept {
    T const left = draw.integer<T>(T{0}, core::max_of<T>);
    T const right = draw.magnitude<T>();
    T const divisor = draw.magnitude<T>();
    return agrees_on_mul_div(left, right, divisor);
}

// checked_mul_div agrees with the long division of the exact product: over
// each triple of 4-bit values, over the edges of each width, and over the
// drawn triples of a property of each width.
void test_mul_div_against_long_division(Test const& test, PropertyPlan const& plan) {
    for (unsigned left = 0; left < 16; ++left) {
        for (unsigned right = 0; right < 16; ++right) {
            for (unsigned divisor = 0; divisor < 16; ++divisor) {
                CRUCIBLE_FATAL_INVARIANT(agrees_on_mul_div(static_cast<std::uint8_t>(left * 17),
                                                           static_cast<std::uint8_t>(right * 17),
                                                           static_cast<std::uint8_t>(divisor)));
            }
        }
    }
    std::uint64_t const top = core::max_of<std::uint64_t>;
    CRUCIBLE_FATAL_INVARIANT(agrees_on_mul_div(top, top, top));
    CRUCIBLE_FATAL_INVARIANT(agrees_on_mul_div(top, top, top - 1));
    CRUCIBLE_FATAL_INVARIANT(agrees_on_mul_div(top, std::uint64_t{1}, std::uint64_t{1}));
    CRUCIBLE_FATAL_INVARIANT(agrees_on_mul_div(top, std::uint64_t{2}, std::uint64_t{2}));
    CRUCIBLE_FATAL_INVARIANT(agrees_on_mul_div(top, std::uint64_t{2}, std::uint64_t{1}));
    CRUCIBLE_FATAL_INVARIANT(agrees_on_mul_div(std::uint64_t{1} << 63, std::uint64_t{2}, std::uint64_t{2}));
    CRUCIBLE_FATAL_INVARIANT(agrees_on_mul_div(std::uint64_t{0}, top, std::uint64_t{0}));
    CRUCIBLE_FATAL_INVARIANT(
        agrees_on_mul_div(core::max_of<std::uint32_t>, core::max_of<std::uint32_t>, core::max_of<std::uint32_t>));
    CRUCIBLE_FATAL_INVARIANT(agrees_on_mul_div(core::max_of<std::uint32_t>, std::uint32_t{2}, std::uint32_t{1}));
    property(test, plan, "checked_mul_div agrees with the long division", RunCount{100000}, [](Draw& draw) noexcept {
        return agrees_on_drawn_mul_div<std::uint64_t>(draw) && agrees_on_drawn_mul_div<std::uint32_t>(draw)
            && agrees_on_drawn_mul_div<std::uint16_t>(draw);
    });
}

// True when divide_wide gives the quotient of the division of unsigned
// __int128 for high:low by divisor, with high below divisor.  The operands
// pass through opaque, so the door runs its instruction and no constant
// folds.
[[nodiscard]] bool agrees_on_divide_wide(std::uint64_t high, std::uint64_t low, std::uint64_t divisor) noexcept {
    Unsigned128 const dividend = (Unsigned128{high} << 64) | Unsigned128{low};
    std::uint64_t const expected = static_cast<std::uint64_t>((dividend / divisor) & core::max_of<std::uint64_t>);
    return core::divide_wide(opaque(high), opaque(low), opaque(divisor)) == expected;
}

// divide_wide agrees with the division of unsigned __int128: over the edges
// of the divisor (1, 3, 2^32 - 1, 2^32, 2^32 + 1, 2^63 and 2^64 - 1) with a
// high half of zero, of one and of the divisor less one, and over the drawn
// triples of a property, whose divisors take each magnitude.
void test_divide_wide_against_wide_division(Test const& test, PropertyPlan const& plan) {
    std::uint64_t const top = core::max_of<std::uint64_t>;
    core::FixedArray<std::uint64_t, 7> const divisors{std::uint64_t{1},
                                                      std::uint64_t{3},
                                                      std::uint64_t{0xFFFFFFFF},
                                                      std::uint64_t{1} << 32,
                                                      (std::uint64_t{1} << 32) + 1,
                                                      std::uint64_t{1} << 63,
                                                      top};
    core::FixedArray<std::uint64_t, 4> const lows{std::uint64_t{0}, std::uint64_t{1}, std::uint64_t{0x123456789ABCDEF},
                                                  top};
    for (std::uint64_t const divisor : divisors) {
        for (std::uint64_t const low : lows) {
            CRUCIBLE_FATAL_INVARIANT(agrees_on_divide_wide(0, low, divisor));
            CRUCIBLE_FATAL_INVARIANT(agrees_on_divide_wide(divisor - 1, low, divisor));
            if (divisor > 1) CRUCIBLE_FATAL_INVARIANT(agrees_on_divide_wide(1, low, divisor));
        }
    }
    property(test, plan, "divide_wide agrees with the division of 128 bits", RunCount{100000}, [](Draw& draw) noexcept {
        std::uint64_t const drawn = draw.magnitude<std::uint64_t>();
        std::uint64_t const divisor = drawn == 0 ? std::uint64_t{1} : drawn;
        std::uint64_t const high = draw.integer<std::uint64_t>(std::uint64_t{0}, divisor - 1);
        return agrees_on_divide_wide(high, draw.word(), divisor);
    });
}

// gcd agrees with the algorithm of Euclid, also at the minimum of a signed
// type.
template <class T>
[[nodiscard]] std::make_unsigned_t<T> euclid(T left, T right) noexcept {
    Unsigned128 first = magnitude_of(left);
    Unsigned128 second = magnitude_of(right);
    while (second != 0) {
        Unsigned128 const rest = first % second;
        first = second;
        second = rest;
    }
    return static_cast<std::make_unsigned_t<T>>(first);
}

void test_gcd_against_euclid(Test const& test, PropertyPlan const& plan) {
    property(test, plan, "gcd agrees with the algorithm of Euclid", RunCount{100000}, [](Draw& draw) noexcept {
        std::uint64_t const left = draw.word();
        std::uint64_t const right = draw.magnitude<std::uint64_t>();
        std::int64_t const signed_left =
            draw.integer<std::int64_t>(core::min_of<std::int64_t>, core::max_of<std::int64_t>);
        std::int64_t const signed_right = draw.magnitude<std::int64_t>();
        return core::gcd(opaque(left), opaque(right)) == euclid(left, right)
            && core::gcd(opaque(signed_left), opaque(signed_right)) == euclid(signed_left, signed_right);
    });
    CRUCIBLE_FATAL_INVARIANT(core::gcd(opaque(core::min_of<std::int64_t>), std::int64_t{0}) == std::uint64_t{1} << 63);
    CRUCIBLE_FATAL_INVARIANT(core::gcd(opaque(std::int32_t{0}), std::int32_t{0}) == 0u);
}

// The absolute value takes a signed type only.  Each set takes an Integer
// and nothing else: no float, no bool and no character type.
template <class T>
concept HasCheckedAbs = requires(T value) { core::checked_abs(value); };
static_assert(HasCheckedAbs<int> && HasCheckedAbs<std::int64_t>);
static_assert(!HasCheckedAbs<unsigned> && !HasCheckedAbs<std::uint8_t> && !HasCheckedAbs<double>);

template <class T>
concept SomeSetTakes =
    requires(T value) { core::checked_add(value, value); } || requires(T value) { core::wrapping_add(value, value); }
    || requires(T value) { core::saturating_add(value, value); }
    || requires(T value) { core::saturating_div(value, value); };
static_assert(SomeSetTakes<int> && SomeSetTakes<std::uint8_t> && SomeSetTakes<long long>);
static_assert(!SomeSetTakes<double> && !SomeSetTakes<float> && !SomeSetTakes<bool>);
static_assert(!SomeSetTakes<char> && !SomeSetTakes<char8_t> && !SomeSetTakes<wchar_t>);

// The quotient of an exact product takes an unsigned Integer only.
template <class T>
concept TakesMulDiv = requires(T value) { core::checked_mul_div(value, value, value); };
static_assert(TakesMulDiv<std::uint8_t> && TakesMulDiv<std::uint64_t> && TakesMulDiv<unsigned long long>);
static_assert(!TakesMulDiv<int> && !TakesMulDiv<std::int64_t> && !TakesMulDiv<double> && !TakesMulDiv<bool>);

// A zero divisor of saturating_div ends the process, signed and unsigned,
// and a divisor other than 0 returns.
// Each division by 0 runs in a child through expect_dies of the Check family,
// and the division by -1 is the control in the test process.
void test_saturating_div_ends_on_zero(::fixy::TestRunnerCtx const& test) {
    using ::fixy::check::expect_dies;
    expect_dies(
        test, [] noexcept { (void)core::saturating_div(opaque(7), 0); },
        ::foundation::core::TextView{"foundation: fatal: saturating_div got the divisor 0, which gives no quotient"});
    expect_dies(
        test, [] noexcept { (void)core::saturating_div(opaque(std::uint64_t{7}), std::uint64_t{0}); },
        ::foundation::core::TextView{"foundation: fatal: saturating_div got the divisor 0, which gives no quotient"});
    expect_dies(
        test, [] noexcept { (void)core::saturating_div(opaque(core::min_of<int>), 0); },
        ::foundation::core::TextView{"foundation: fatal: saturating_div got the divisor 0, which gives no quotient"});
    CRUCIBLE_FATAL_INVARIANT(core::saturating_div(opaque(core::min_of<int>), -1) == core::max_of<int>);
}

// A zero divisor and a quotient past the type of mul_div_floor end the
// process, each in a child.  The largest quotient that the type holds is
// the control in the test process.
void test_mul_div_floor_ends(::fixy::TestRunnerCtx const& test) {
    using ::fixy::check::expect_dies;
    expect_dies(
        test, [] noexcept { (void)core::mul_div_floor(opaque(std::uint64_t{7}), std::uint64_t{3}, std::uint64_t{0}); },
        ::foundation::core::TextView{"foundation: fatal: mul_div_floor got the divisor 0, which gives no quotient"});
    expect_dies(
        test,
        [] noexcept {
            (void)core::mul_div_floor(opaque(core::max_of<std::uint64_t>), std::uint64_t{2}, std::uint64_t{1});
        },
        ::foundation::core::TextView{"foundation: fatal: mul_div_floor got a quotient that the type does not hold"});
    expect_dies(
        test,
        [] noexcept {
            (void)core::mul_div_floor(opaque(core::max_of<std::uint32_t>), std::uint32_t{3}, std::uint32_t{2});
        },
        ::foundation::core::TextView{"foundation: fatal: mul_div_floor got a quotient that the type does not hold"});
    CRUCIBLE_FATAL_INVARIANT(
        core::mul_div_floor(opaque(core::max_of<std::uint64_t>), std::uint64_t{2}, std::uint64_t{2})
        == core::max_of<std::uint64_t>);
}

// divide_wide ends the process for a high half at the divisor and past it,
// whose quotient passes 64 bits, and for the divisor 0, before its
// instruction runs.
void test_divide_wide_ends(::fixy::TestRunnerCtx const& test) {
    using ::fixy::check::expect_dies;
    ::foundation::core::TextView const reason{
        "foundation: fatal: divide_wide got a high half at or past the divisor, so the quotient passes 64 bits"};
    expect_dies(
        test, [] noexcept { (void)core::divide_wide(opaque(std::uint64_t{5}), std::uint64_t{0}, std::uint64_t{5}); },
        reason);
    expect_dies(
        test, [] noexcept { (void)core::divide_wide(opaque(std::uint64_t{9}), std::uint64_t{0}, std::uint64_t{5}); },
        reason);
    expect_dies(
        test, [] noexcept { (void)core::divide_wide(opaque(std::uint64_t{0}), std::uint64_t{7}, std::uint64_t{0}); },
        reason);
}

using StrictInt32 = core::Strict<std::int32_t>;
using StrictWord = core::Strict<std::uint64_t>;
using StrictCount = core::Strict<std::uint32_t>;

// The three sums of a plain integer that wrap with no report under the
// flags of each build: INT32_MAX + 1, UINT64_MAX + 2 and 0u - 1.  Each one of
// Strict<T> ends the process in a child, with the operands in the report.
// The product 2^62 * 8 of two sizes ends too.  The largest exact result of
// each is the control in the test process.
void test_strict_sums_end(::fixy::TestRunnerCtx const& test) {
    using ::fixy::check::expect_dies;
    expect_dies(
        test, [] noexcept { (void)(StrictInt32{opaque(core::max_of<std::int32_t>)} + StrictInt32{std::int32_t{1}}); },
        ::foundation::core::TextView{
            "foundation: fatal: strict_add got 2147483647 and 1, whose sum does not fit the signed type of 32 bits"});
    expect_dies(
        test, [] noexcept { (void)(StrictWord{opaque(core::max_of<std::uint64_t>)} + StrictWord{std::uint64_t{2}}); },
        ::foundation::core::TextView{"foundation: fatal: strict_add got 18446744073709551615 and 2, whose sum does not "
                                     "fit the unsigned type of 64 bits"});
    expect_dies(
        test, [] noexcept { (void)(StrictCount{opaque(std::uint32_t{0})} - StrictCount{std::uint32_t{1}}); },
        ::foundation::core::TextView{
            "foundation: fatal: strict_sub got 0 and 1, whose difference does not fit the unsigned type of 32 bits"});
    expect_dies(
        test,
        [] noexcept {
            (void)(core::Strict<std::size_t>{opaque(std::size_t{1} << 62)} * core::Strict<std::size_t>{std::size_t{8}});
        },
        ::foundation::core::TextView{"foundation: fatal: strict_mul got 4611686018427387904 and 8, whose product does "
                                     "not fit the unsigned type of 64 bits"});
    CRUCIBLE_FATAL_INVARIANT((StrictInt32{opaque(core::max_of<std::int32_t> - 1)} + StrictInt32{std::int32_t{1}}).raw()
                             == core::max_of<std::int32_t>);
    CRUCIBLE_FATAL_INVARIANT((StrictWord{opaque(core::max_of<std::uint64_t> - 2)} + StrictWord{std::uint64_t{2}}).raw()
                             == core::max_of<std::uint64_t>);
    CRUCIBLE_FATAL_INVARIANT((StrictCount{opaque(std::uint32_t{1})} - StrictCount{std::uint32_t{1}}).raw() == 0u);
    CRUCIBLE_FATAL_INVARIANT(
        (core::Strict<std::size_t>{opaque(std::size_t{1} << 60)} * core::Strict<std::size_t>{std::size_t{8}}).raw()
        == std::size_t{1} << 63);
}

// Each other refusal of a strict form ends the process in a child, with the
// operands and the cause in the report.
void test_strict_refusals_end(::fixy::TestRunnerCtx const& test) {
    using ::fixy::check::expect_dies;
    expect_dies(
        test, [] noexcept { (void)core::strict_mul(opaque(core::min_of<std::int8_t>), std::int8_t{-1}); },
        ::foundation::core::TextView{
            "foundation: fatal: strict_mul got -128 and -1, whose product does not fit the signed type of 8 bits"});
    expect_dies(
        test, [] noexcept { (void)core::strict_div(opaque(7), 0); },
        ::foundation::core::TextView{"foundation: fatal: strict_div got 7 and the divisor 0, which gives no quotient"});
    expect_dies(
        test, [] noexcept { (void)core::strict_div(opaque(core::min_of<int>), -1); },
        ::foundation::core::TextView{
            "foundation: fatal: strict_div got -2147483648 and -1, whose quotient does not fit the signed type of 32 "
            "bits"});
    expect_dies(
        test, [] noexcept { (void)core::strict_rem(opaque(std::int64_t{-7}), std::int64_t{0}); },
        ::foundation::core::TextView{
            "foundation: fatal: strict_rem got -7 and the divisor 0, which gives no remainder"});
    expect_dies(
        test, [] noexcept { (void)core::strict_shl(opaque(1), 32); },
        ::foundation::core::TextView{"foundation: fatal: strict_shl got 1 and the count 32, which is not in [0, 32)"});
    expect_dies(
        test, [] noexcept { (void)core::strict_shl(opaque(-1), -1); },
        ::foundation::core::TextView{"foundation: fatal: strict_shl got -1 and the count -1, which is not in [0, 32)"});
    expect_dies(
        test, [] noexcept { (void)core::strict_shl(opaque(std::uint8_t{0x81}), 1); },
        ::foundation::core::TextView{"foundation: fatal: strict_shl got 129 and the count 1, whose product by 2^count "
                                     "does not fit the unsigned type of 8 bits"});
    expect_dies(
        test, [] noexcept { (void)core::strict_shr(opaque(std::uint64_t{1}), 64); },
        ::foundation::core::TextView{"foundation: fatal: strict_shr got 1 and the count 64, which is not in [0, 64)"});
    expect_dies(
        test, [] noexcept { (void)core::strict_align_up(opaque(core::max_of<std::uint64_t>), std::uint64_t{8}); },
        ::foundation::core::TextView{"foundation: fatal: strict_align_up got 18446744073709551615 and the alignment 8, "
                                     "whose multiple does not fit the unsigned type of 64 bits"});
    expect_dies(
        test, [] noexcept { (void)core::strict_align_up(opaque(std::uint32_t{5}), std::uint32_t{3}); },
        ::foundation::core::TextView{
            "foundation: fatal: strict_align_up got 5 and the alignment 3, which is not a power of two"});
    CRUCIBLE_FATAL_INVARIANT(core::strict_rem(opaque(core::min_of<int>), -1) == 0);
    CRUCIBLE_FATAL_INVARIANT(core::strict_shl(opaque(-1), 31) == core::min_of<int>);
    CRUCIBLE_FATAL_INVARIANT(core::strict_align_up(opaque(core::max_of<std::uint64_t> - 7), std::uint64_t{8})
                             == core::max_of<std::uint64_t> - 7);
    CRUCIBLE_FATAL_INVARIANT(core::strict_align_up(opaque(std::uint32_t{5}), std::uint32_t{4}) == 8u);
}

// A strict function that refuses names the site of its caller.
[[gnu::noinline]] std::uint64_t add_two_past_the_top(std::uint64_t value) noexcept {
    return core::strict_add(value, std::uint64_t{2});
}

void test_strict_report_names_the_caller(::fixy::TestRunnerCtx const& test) {
    using ::fixy::check::expect_dies;
    expect_dies(
        test, [] noexcept { (void)add_two_past_the_top(opaque(core::max_of<std::uint64_t>)); },
        ::foundation::core::TextView{" in add_two_past_the_top\n"});
    CRUCIBLE_FATAL_INVARIANT(add_two_past_the_top(opaque(std::uint64_t{1})) == 3u);
}

// The compound forms of Strict<T> are the strict forms, the default value is
// zero, and the order of two Strict values is the order of their numbers.
void test_strict_compound_forms() {
    StrictCount total{};
    CRUCIBLE_FATAL_INVARIANT(total.raw() == 0u);
    total += StrictCount{opaque(std::uint32_t{12})};
    total -= StrictCount{std::uint32_t{2}};
    total *= StrictCount{std::uint32_t{3}};
    CRUCIBLE_FATAL_INVARIANT(total.raw() == 30u);
    total /= StrictCount{std::uint32_t{4}};
    CRUCIBLE_FATAL_INVARIANT(total.raw() == 7u);
    total %= StrictCount{std::uint32_t{4}};
    CRUCIBLE_FATAL_INVARIANT(total.raw() == 3u);
    total <<= 4;
    CRUCIBLE_FATAL_INVARIANT(total.raw() == 48u);
    total >>= 3;
    CRUCIBLE_FATAL_INVARIANT(total == StrictCount{std::uint32_t{6}});
    CRUCIBLE_FATAL_INVARIANT(total < StrictCount{std::uint32_t{7}} && total > StrictCount{std::uint32_t{5}});
    CRUCIBLE_FATAL_INVARIANT((StrictInt32{opaque(std::int32_t{-7})} >> 1).raw() == -4);
}

}  // namespace

int crucible::test::run_properties(Test const& test, PropertyPlan const& plan) {
    test_each_pair_of_bytes();
    test_edges_of_each_width();
    test_drawn_pairs_of_each_width(test, plan);
    test_widening_mul(test, plan);
    test_gcd_against_euclid(test, plan);
    test_mul_div_against_long_division(test, plan);
    test_divide_wide_against_wide_division(test, plan);
    test_saturating_div_ends_on_zero(test);
    test_mul_div_floor_ends(test);
    test_divide_wide_ends(test);
    test_strict_sums_end(test);
    test_strict_refusals_end(test);
    test_strict_report_names_the_caller(test);
    test_strict_compound_forms();
    return 0;
}
