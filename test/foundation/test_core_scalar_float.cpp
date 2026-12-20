// Tests of foundation/core/Float.h at run time.  Each class, sign_bit, abs,
// copy_sign and total_key is compared with a model that reads the bits of
// the value, over the drawn bit patterns of float and double and over each
// edge pattern: each sign, 0, the subnormal values, the normal limits, the
// infinities and the NaNs of each payload.  total_key is one to one, so a
// compare of two keys is a compare of two bit patterns, and it keeps the
// order of the drawn values of the float draw.  sqrt gives the canonical NaN
// for each negative value and each NaN, and fma rounds one time.
// convert_wide_to_double gives the bits of the conversion of unsigned
// __int128 of the compiler, over the ties of the round at each position of
// the leading bit and over drawn words.  The draws come from properties of
// fixy/check/Property.h, which shrink a failure to a small input.  The
// differential test against the standard library is
// test_core_scalar_oracle.cpp.

#include <foundation/core/Array.h>
#include <foundation/core/Float.h>
#include <foundation/core/Scalar.h>

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>
#include <foundation/Platform.h>

#include "property_main.h"

#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace fp = ::foundation::core::fp;
using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using Test = ::fixy::TestRunnerCtx;

// The value, through a call that the optimizer cannot read, so each
// operation runs at run time.
template <class T>
[[gnu::noipa, nodiscard]] T opaque(T value) noexcept {
    return value;
}

// The layout of the bits of a Float.
template <class T>
struct Layout;

template <>
struct Layout<float> {
    using Word = std::uint32_t;
    static constexpr int significand = 23;
    static constexpr Word exponent_mask = 0xFFu;
    static constexpr Word quiet_nan = 0x7FC00000u;
};

template <>
struct Layout<double> {
    using Word = std::uint64_t;
    static constexpr int significand = 52;
    static constexpr Word exponent_mask = 0x7FFu;
    static constexpr Word quiet_nan = 0x7FF8000000000000u;
};

template <class T>
using WordOf = typename Layout<T>::Word;

template <class T>
inline constexpr WordOf<T> sign_mask = static_cast<WordOf<T>>(WordOf<T>{1} << (core::bits_of<T> - 1));

// The value of a bit pattern.  Each bit pattern of a Float is a value.
template <class T>
[[nodiscard]] T value_of(WordOf<T> bits) {
    return core::decode<T>(bits).expect("each bit pattern of a Float is a value");
}

// The key of the total order of a bit pattern: each bit flipped for a
// negative pattern, and the sign bit set for each other pattern.
template <class T>
[[nodiscard]] WordOf<T> model_key(WordOf<T> bits) noexcept {
    if ((bits & sign_mask<T>) != 0) return static_cast<WordOf<T>>(~bits);
    return static_cast<WordOf<T>>(bits | sign_mask<T>);
}

template <class T>
[[nodiscard]] WordOf<T> exponent_of(WordOf<T> bits) noexcept {
    return static_cast<WordOf<T>>((bits >> Layout<T>::significand) & Layout<T>::exponent_mask);
}

template <class T>
[[nodiscard]] WordOf<T> fraction_of(WordOf<T> bits) noexcept {
    return static_cast<WordOf<T>>(bits & static_cast<WordOf<T>>((WordOf<T>{1} << Layout<T>::significand) - 1));
}

// True when each operation of the bits agrees with the model on bits, and
// copy_sign takes the sign of other.
template <class T>
[[nodiscard]] bool agrees_on_bits(WordOf<T> bits, WordOf<T> other) noexcept {
    T const value = value_of<T>(bits);
    WordOf<T> const exponent = exponent_of<T>(bits);
    WordOf<T> const fraction = fraction_of<T>(bits);
    bool const is_top = exponent == Layout<T>::exponent_mask;
    bool const is_nan = is_top && fraction != 0;
    if (fp::total_key(opaque(value)) != model_key<T>(bits)) return false;
    if (fp::is_nan(opaque(value)) != is_nan) return false;
    if (fp::is_inf(opaque(value)) != (is_top && fraction == 0)) return false;
    if (fp::is_finite(opaque(value)) != !is_top) return false;
    if (fp::is_normal(opaque(value)) != (exponent != 0 && !is_top)) return false;
    if (fp::sign_bit(opaque(value)) != ((bits & sign_mask<T>) != 0)) return false;

    // abs and copy_sign change only the sign bit, also of a NaN.
    WordOf<T> const magnitude = static_cast<WordOf<T>>(bits & static_cast<WordOf<T>>(~sign_mask<T>));
    WordOf<T> const signed_copy = static_cast<WordOf<T>>(magnitude | (other & sign_mask<T>));
    if (fp::total_key(fp::abs(opaque(value))) != model_key<T>(magnitude)) return false;
    if (fp::total_key(fp::copy_sign(opaque(value), opaque(value_of<T>(other)))) != model_key<T>(signed_copy)) {
        return false;
    }

    // sqrt: the canonical NaN for each NaN and each value below -0.
    bool const is_negative = (bits & sign_mask<T>) != 0 && magnitude != 0;
    if (is_nan || is_negative) {
        return fp::total_key(fp::sqrt(opaque(value))) == model_key<T>(Layout<T>::quiet_nan);
    }
    return !fp::is_nan(fp::sqrt(opaque(value)));
}

// Each edge pattern of the type, with each sign.
template <class T>
void for_each_edge(auto&& body) {
    WordOf<T> const top = static_cast<WordOf<T>>(Layout<T>::exponent_mask << Layout<T>::significand);
    WordOf<T> const fraction = static_cast<WordOf<T>>((WordOf<T>{1} << Layout<T>::significand) - 1);
    WordOf<T> const quiet_bit = static_cast<WordOf<T>>(WordOf<T>{1} << (Layout<T>::significand - 1));
    WordOf<T> const one = static_cast<WordOf<T>>(WordOf<T>{1} << Layout<T>::significand);
    core::FixedArray<WordOf<T>, 10> const patterns{WordOf<T>{0},
                                                   WordOf<T>{1},
                                                   fraction,
                                                   one,
                                                   static_cast<WordOf<T>>(top - 1),
                                                   top,
                                                   static_cast<WordOf<T>>(top | 1u),
                                                   static_cast<WordOf<T>>(top | quiet_bit),
                                                   static_cast<WordOf<T>>(top | fraction),
                                                   static_cast<WordOf<T>>(top | quiet_bit | 1u)};
    for (WordOf<T> const pattern : patterns) {
        body(pattern);
        body(static_cast<WordOf<T>>(pattern | sign_mask<T>));
    }
}

// The property: each operation agrees with the model on a drawn bit pattern,
// on the same pattern with the top exponent, which reaches the infinities
// and the NaNs that a uniform draw almost never gives, and on the same
// pattern with an exponent below the top.
template <class T>
void test_each_operation_of_the_bits(Test const& test, PropertyPlan const& plan, core::TextView name) {
    auto const check_against_each_edge = [](WordOf<T> edge) {
        for_each_edge<T>([edge](WordOf<T> other) { CRUCIBLE_FATAL_INVARIANT(agrees_on_bits<T>(edge, other)); });
    };
    for_each_edge<T>(check_against_each_edge);
    property(test, plan, name, RunCount{200000}, [](Draw& draw) noexcept {
        WordOf<T> const bits = draw.integer<WordOf<T>>(0, core::max_of<WordOf<T>>);
        WordOf<T> const other = draw.integer<WordOf<T>>(0, core::max_of<WordOf<T>>);
        WordOf<T> const top = static_cast<WordOf<T>>(Layout<T>::exponent_mask << Layout<T>::significand);
        return agrees_on_bits<T>(bits, other) && agrees_on_bits<T>(static_cast<WordOf<T>>(bits | top), other)
            && agrees_on_bits<T>(static_cast<WordOf<T>>(bits & static_cast<WordOf<T>>(~top)), other);
    });
}

// The key keeps the order of two values of the float draw, which gives the
// zeros, the subnormal limits and the infinities in about half of its
// draws.  -0 and +0 compare equal, and the key puts -0 first.
template <class T>
void test_total_key_keeps_the_order(Test const& test, PropertyPlan const& plan, core::TextView name) {
    property(test, plan, name, RunCount{200000}, [](Draw& draw) noexcept {
        T const left = draw.floating<T>();
        T const right = draw.floating<T>();
        if (fp::is_nan(left) || fp::is_nan(right)) return true;
        if (left < right) return fp::total_key(opaque(left)) < fp::total_key(opaque(right));
        if (right < left) return fp::total_key(opaque(right)) < fp::total_key(opaque(left));
        return true;
    });
    CRUCIBLE_FATAL_INVARIANT(fp::total_key(opaque(-T{0})) < fp::total_key(opaque(T{0})));
}

// sqrt of a square is exact, sqrt of +inf is +inf, and sqrt keeps -0.
template <class T>
void test_sqrt_of_squares_and_limits(Test const& test, PropertyPlan const& plan, core::TextView name) {
    property(test, plan, name, RunCount{100000}, [](Draw& draw) noexcept {
        std::uint64_t const highest = sizeof(T) == 4 ? (std::uint64_t{1} << 12) - 1 : (std::uint64_t{1} << 26) - 1;
        auto const root = static_cast<T>(draw.integer<std::uint64_t>(0, highest));
        return fp::total_key(fp::sqrt(opaque(root * root))) == fp::total_key(root);
    });
    CRUCIBLE_FATAL_INVARIANT(fp::total_key(fp::sqrt(opaque(core::infinity_of<T>)))
                             == fp::total_key(core::infinity_of<T>));
    CRUCIBLE_FATAL_INVARIANT(fp::total_key(fp::sqrt(opaque(-T{0}))) == fp::total_key(-T{0}));
    CRUCIBLE_FATAL_INVARIANT(fp::total_key(fp::sqrt(opaque(-core::infinity_of<T>)))
                             == fp::total_key(core::quiet_nan_of<T>));
}

// fma of small integers is exact, an fma that overflows gives an infinity,
// and the one rounding keeps the low bits of a product.
void test_fma_rounds_one_time(Test const& test, PropertyPlan const& plan) {
    property(test, plan, "fma of small integers is exact", RunCount{100000}, [](Draw& draw) noexcept {
        constexpr std::int64_t bound = std::int64_t{1} << 20;
        std::int64_t const left = draw.integer<std::int64_t>(-bound, bound - 1);
        std::int64_t const right = draw.integer<std::int64_t>(-bound, bound - 1);
        std::int64_t const addend = draw.integer<std::int64_t>(-bound, bound - 1);
        double const exact = static_cast<double>(left * right + addend);
        double const fused =
            fp::fma(opaque(static_cast<double>(left)), opaque(static_cast<double>(right)), static_cast<double>(addend));
        return fp::total_key(fused) == fp::total_key(exact);
    });
    CRUCIBLE_FATAL_INVARIANT(fp::total_key(fp::fma(opaque(0.1), opaque(10.0), -1.0)) == fp::total_key(0x1p-54));
    CRUCIBLE_FATAL_INVARIANT(fp::total_key(fp::fma(opaque(1e300), opaque(1e300), 0.0))
                             == fp::total_key(core::infinity_of<double>));
    CRUCIBLE_FATAL_INVARIANT(fp::total_key(fp::fma(opaque(3.0f), opaque(4.0f), 5.0f)) == fp::total_key(17.0f));
}

__extension__ using Unsigned128 = unsigned __int128;

// True when convert_wide_to_double gives the bits of the conversion of
// unsigned __int128 of the compiler, which calls __floatuntidf of libgcc.
// The operands pass through opaque, so no conversion folds.
[[nodiscard]] bool agrees_on_wide_conversion(Unsigned128 value) noexcept {
    auto const high = static_cast<std::uint64_t>((value >> 64) & core::max_of<std::uint64_t>);
    auto const low = static_cast<std::uint64_t>(value & core::max_of<std::uint64_t>);
    return fp::total_key(fp::convert_wide_to_double(opaque(high), opaque(low)))
        == fp::total_key(static_cast<double>(opaque(value)));
}

// convert_wide_to_double agrees with the conversion of unsigned __int128 over
// the edges and over the drawn words of a property.  The edges are 2^53, 2^64
// and the neighbors of each, each word of all ones, which rounds up to a power
// of two, and, at each position of the leading bit, the tie of the round with
// an even last bit, each neighbor of that tie, and the tie with an odd last
// bit.  The drawn high half takes each magnitude, and the drawn low half has a
// drawn count of zero bits at its end, so a tie can occur.
void test_convert_wide_to_double(Test const& test, PropertyPlan const& plan) {
    Unsigned128 const one = 1;
    for (std::uint64_t step = 0; step <= 3; ++step) {
        CRUCIBLE_FATAL_INVARIANT(agrees_on_wide_conversion((one << 53) + step));
        CRUCIBLE_FATAL_INVARIANT(agrees_on_wide_conversion((one << 53) - step));
        CRUCIBLE_FATAL_INVARIANT(agrees_on_wide_conversion((one << 64) + step));
        CRUCIBLE_FATAL_INVARIANT(agrees_on_wide_conversion((one << 64) - step));
    }
    for (int position = 0; position < 128; ++position) {
        CRUCIBLE_FATAL_INVARIANT(agrees_on_wide_conversion(~Unsigned128{0} >> position));
    }
    for (int position = 53; position < 128; ++position) {
        Unsigned128 const leading = one << position;
        Unsigned128 const half = one << (position - 53);
        Unsigned128 const unit = one << (position - 52);
        CRUCIBLE_FATAL_INVARIANT(agrees_on_wide_conversion(leading + half));
        CRUCIBLE_FATAL_INVARIANT(agrees_on_wide_conversion(leading + half - 1));
        CRUCIBLE_FATAL_INVARIANT(agrees_on_wide_conversion(leading + half + 1));
        CRUCIBLE_FATAL_INVARIANT(agrees_on_wide_conversion(leading + unit + half));
    }
    property(test, plan, "convert_wide_to_double agrees with the conversion of 128 bits", RunCount{100000},
             [](Draw& draw) noexcept {
                 std::uint64_t const high = draw.magnitude<std::uint64_t>();
                 std::uint64_t const low = draw.word() << draw.integer<std::uint64_t>(0, 63);
                 return agrees_on_wide_conversion((Unsigned128{high} << 64) | Unsigned128{low});
             });
}

}  // namespace

int crucible::test::run_properties(Test const& test, PropertyPlan const& plan) {
    test_each_operation_of_the_bits<float>(test, plan, "each operation of the bits of a float agrees with the model");
    test_each_operation_of_the_bits<double>(test, plan, "each operation of the bits of a double agrees with the model");
    test_total_key_keeps_the_order<float>(test, plan, "the key of a float keeps the order");
    test_total_key_keeps_the_order<double>(test, plan, "the key of a double keeps the order");
    test_sqrt_of_squares_and_limits<float>(test, plan, "sqrt of the square of a float is exact");
    test_sqrt_of_squares_and_limits<double>(test, plan, "sqrt of the square of a double is exact");
    test_fma_rounds_one_time(test, plan);
    test_convert_wide_to_double(test, plan);
    return 0;
}
