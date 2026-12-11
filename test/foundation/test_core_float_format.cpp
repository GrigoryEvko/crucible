// Tests of the text of a float and a double in the Report family
// (foundation/core/Report.h and foundation/core/Format.h): the shortest
// digits that read back to the value, in the form of std::to_chars with no
// format.
//
// The edge values have their exact texts.  The oracle compares the text of
// format() with the text of std::to_chars, byte for byte, and std::from_chars
// reads the oracle text back to the bits of the value.  The inputs are
// Philox-seeded bit patterns of each class of value: each bit pattern, the
// two ends and a middle of each binade, the subnormals, the band of plain
// integers above the last exact integer, and the floats near each power of
// ten.  The drawn inputs run as properties of fixy/check/Property.h, which
// shrink a failure to a simple bit pattern.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/core/Format.h>
#include <foundation/core/Scalar.h>
#include <foundation/effects/Effect.h>

#include <foundation/Quarantine.h>

#include "property_main.h"

#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::decode;
using ::foundation::core::FixedText;
using ::foundation::core::format;
using ::foundation::core::TextView;

// The most characters of the text of a double, with a margin.
constexpr std::size_t float_text_capacity = 32;

[[nodiscard]] double double_of(std::uint64_t bits) {
    return decode<double>(bits).expect("each bit pattern of 64 bits is a double");
}

[[nodiscard]] float float_of(std::uint32_t bits) {
    return decode<float>(bits).expect("each bit pattern of 32 bits is a float");
}

// The text of format() for one value.
template <class Float>
[[nodiscard]] TextView text_of(FixedText<float_text_capacity>& out, Float value) {
    return format(out, "{}", value).expect("the text of a floating value fits 32 characters");
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[std-chars]: std::to_chars and std::from_chars give the text that the Report family writes")
#include <charconv>

namespace {

// The length of the text that std::to_chars writes for value.
template <class Float>
[[nodiscard]] std::size_t oracle_length(Float value) noexcept {
    char text[64] = {};
    std::to_chars_result const written = std::to_chars(text, text + sizeof text, value);
    return written.ec == std::errc{} ? static_cast<std::size_t>(written.ptr - text) : 0U;
}

// The character at index of the text of std::to_chars, or a zero byte past
// its end.
template <class Float>
[[nodiscard]] char oracle_character(Float value, std::size_t index) noexcept {
    char text[64] = {};
    std::to_chars_result const written = std::to_chars(text, text + sizeof text, value);
    std::size_t const length = static_cast<std::size_t>(written.ptr - text);
    return index < length ? text[index] : '\0';
}

// True when std::from_chars reads the text of std::to_chars back to the bits
// of value.  A NaN reads back as a NaN.
template <class Float>
[[nodiscard]] bool oracle_reads_back(Float value) noexcept {
    char text[64] = {};
    std::to_chars_result const written = std::to_chars(text, text + sizeof text, value);
    Float back{};
    std::from_chars_result const read = std::from_chars(text, written.ptr, back);
    if (read.ec != std::errc{} || read.ptr != written.ptr) return false;
    if (__builtin_isnan(value)) return __builtin_isnan(back);
    return __builtin_memcmp(&back, &value, sizeof(Float)) == 0;
}

// The bits of the value that std::from_chars reads from "1e" and the power.
template <class Float, class Bits>
[[nodiscard]] Bits power_of_ten_bits(int power) noexcept {
    char text[16] = {'1', 'e'};
    std::to_chars_result const written = std::to_chars(text + 2, text + sizeof text, power);
    Float value{};
    static_cast<void>(std::from_chars(text, written.ptr, value));
    return __builtin_bit_cast(Bits, value);
}

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// The text of one character of a float text, as a literal.  A float text
// holds digits, a point, a sign, the letter of the exponent and the letters
// of inf and nan.
[[nodiscard]] TextView piece_of(char character) {
    switch (character) {
        case '0':
            return TextView{"0"};
        case '1':
            return TextView{"1"};
        case '2':
            return TextView{"2"};
        case '3':
            return TextView{"3"};
        case '4':
            return TextView{"4"};
        case '5':
            return TextView{"5"};
        case '6':
            return TextView{"6"};
        case '7':
            return TextView{"7"};
        case '8':
            return TextView{"8"};
        case '9':
            return TextView{"9"};
        case '.':
            return TextView{"."};
        case '-':
            return TextView{"-"};
        case '+':
            return TextView{"+"};
        case 'e':
            return TextView{"e"};
        case 'i':
            return TextView{"i"};
        case 'n':
            return TextView{"n"};
        case 'f':
            return TextView{"f"};
        case 'a':
            return TextView{"a"};
        case '\0':
            return TextView{};
        default:
            ::fixy::fatal("std::to_chars wrote a character that no float text holds");
    }
}

// The text of std::to_chars for value, in out: 32 pieces of one character
// each, and an empty piece past the end of the text.
template <class Float>
[[nodiscard]] TextView oracle_text(FixedText<float_text_capacity>& out, Float value) {
    auto const piece = [value](std::size_t index) { return piece_of(oracle_character(value, index)); };
    return format(out, "{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}{}", piece(0), piece(1), piece(2),
                  piece(3), piece(4), piece(5), piece(6), piece(7), piece(8), piece(9), piece(10), piece(11), piece(12),
                  piece(13), piece(14), piece(15), piece(16), piece(17), piece(18), piece(19), piece(20), piece(21),
                  piece(22), piece(23), piece(24), piece(25), piece(26), piece(27), piece(28), piece(29), piece(30),
                  piece(31))
        .expect("the text of std::to_chars fits 32 characters");
}

// The count of the values that agree with the oracle.  A value that does not
// agree ends the test with its bits and its text.
std::uint64_t agreed_values = 0;

// True when the text of format() is the text of std::to_chars, and that
// text reads back to the value.
template <class Float>
[[nodiscard]] bool agrees_with_oracle(Float value) {
    FixedText<float_text_capacity> ours{};
    FixedText<float_text_capacity> theirs{};
    TextView const text = text_of(ours, value);
    bool const is_agreed =
        text == oracle_text(theirs, value) && text.size() == oracle_length(value) && oracle_reads_back(value);
    agreed_values += is_agreed ? 1U : 0U;
    return is_agreed;
}

[[nodiscard]] bool agrees_double(std::uint64_t bits) { return agrees_with_oracle(double_of(bits)); }

[[nodiscard]] bool agrees_float(std::uint32_t bits) { return agrees_with_oracle(float_of(bits)); }

// Ends the test with the bits of a fixed value whose text is not the text
// of std::to_chars.
void expect_double(std::uint64_t bits) {
    if (agrees_double(bits)) return;
    ::fixy::fatal("the text of the double with the bits {} is not the text of std::to_chars", bits);
}

void expect_float(std::uint32_t bits) {
    if (agrees_float(bits)) return;
    ::fixy::fatal("the text of the float with the bits {} is not the text of std::to_chars", bits);
}

// The edge values and their exact texts.
void test_edge_values_have_their_texts() {
    FixedText<float_text_capacity> text;
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 0.0) == TextView{"0"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, -0.0) == TextView{"-0"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, double_of(0x7FF0000000000000ULL)) == TextView{"inf"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, double_of(0xFFF0000000000000ULL)) == TextView{"-inf"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, double_of(0x7FF8000000000000ULL)) == TextView{"nan"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, double_of(0xFFF8000000000000ULL)) == TextView{"-nan"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, double_of(0x7FF0000000000001ULL)) == TextView{"nan"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, double_of(0x7FF4000000ABCDEFULL)) == TextView{"nan"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, double_of(0x0000000000000001ULL)) == TextView{"5e-324"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, double_of(0x000FFFFFFFFFFFFFULL)) == TextView{"2.225073858507201e-308"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, double_of(0x0010000000000000ULL)) == TextView{"2.2250738585072014e-308"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, double_of(0x7FEFFFFFFFFFFFFFULL)) == TextView{"1.7976931348623157e+308"});
    CRUCIBLE_TEST_ASSERT(kTest,
                         text_of(text, double_of(0xFFEFFFFFFFFFFFFFULL)) == TextView{"-1.7976931348623157e+308"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 0.1) == TextView{"0.1"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 1.0 / 3.0) == TextView{"0.3333333333333333"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 9.5e-5) == TextView{"9.5e-05"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 1e-4) == TextView{"1e-04"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 0.001) == TextView{"0.001"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 1e15) == TextView{"1e+15"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 1e22) == TextView{"1e+22"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 1e23) == TextView{"1e+23"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 123456789.0) == TextView{"123456789"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 9007199254740993.0) == TextView{"9007199254740992"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 123456789012345680000.0) == TextView{"123456789012345683968"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 1.5e300) == TextView{"1.5e+300"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 0.0f) == TextView{"0"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, -0.0f) == TextView{"-0"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, float_of(0x00000001U)) == TextView{"1e-45"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, float_of(0x7F7FFFFFU)) == TextView{"3.4028235e+38"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, float_of(0x7F800000U)) == TextView{"inf"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, float_of(0xFFC00000U)) == TextView{"-nan"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 0.1f) == TextView{"0.1"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 1e7f) == TextView{"1e+07"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 16777217.0f) == TextView{"16777216"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(text, 12345679360.0f) == TextView{"12345679872"});
}

// A float in a longer text: format() and report() take a float as each other
// argument.
void test_float_mixes_with_other_arguments() {
    FixedText<64> text;
    TextView const mixed = format(text, "{} of {} at {}", 0.25, 3, 2.5f).expect("the text fits 64 characters");
    CRUCIBLE_TEST_ASSERT(kTest, mixed == TextView{"0.25 of 3 at 2.5"});
    ::fixy::report(::fixy::Sink::Out, "test_core_float_format: a ratio of {} and {}\n", 0.5, -1.25f);
}

// Each bit pattern: the high bits choose the binade, so each class of value
// occurs.
void test_random_bit_patterns_agree_with_the_oracle(PropertyPlan const& plan) {
    property(kTest, plan, "the text of each bit pattern agrees with std::to_chars", RunCount{20000},
             [](Draw& draw) noexcept {
                 std::uint64_t const double_bits = draw.word();
                 std::uint32_t const float_bits = draw.integer<std::uint32_t>(0, 0xFFFFFFFFU);
                 return agrees_double(double_bits) && agrees_float(float_bits);
             });
}

// Each binade at its smallest mantissa, where the gap below is half of the
// gap above, and at its largest mantissa, with each sign.
void test_each_binade_agrees_with_the_oracle() {
    for (std::uint64_t biased = 0; biased < 0x7FFU; ++biased) {
        for (std::uint64_t sign = 0; sign < 2U; ++sign) {
            std::uint64_t const base = (sign << 63U) | (biased << 52U);
            expect_double(base);
            expect_double(base | 1U);
            expect_double(base | 0x000FFFFFFFFFFFFFULL);
        }
    }
    for (std::uint32_t biased = 0; biased < 0xFFU; ++biased) {
        for (std::uint32_t sign = 0; sign < 2U; ++sign) {
            std::uint32_t const base = (sign << 31U) | (biased << 23U);
            expect_float(base);
            expect_float(base | 1U);
            expect_float(base | 0x007FFFFFU);
        }
    }
}

// A random mantissa of a random binade with each sign, about two runs for
// each binade of a double.
void test_random_mantissa_of_each_binade_agrees_with_the_oracle(PropertyPlan const& plan) {
    property(kTest, plan, "a random mantissa of a binade agrees with std::to_chars", RunCount{4096},
             [](Draw& draw) noexcept {
                 std::uint64_t const double_biased = draw.integer<std::uint64_t>(0, 0x7FEU);
                 std::uint64_t const double_mantissa = draw.integer<std::uint64_t>(0, 0x000FFFFFFFFFFFFFULL);
                 std::uint32_t const float_biased = draw.integer<std::uint32_t>(0, 0xFEU);
                 std::uint32_t const float_mantissa = draw.integer<std::uint32_t>(0, 0x007FFFFFU);
                 std::uint64_t const double_sign = draw.boolean() ? std::uint64_t{1} << 63U : 0U;
                 std::uint32_t const float_sign = draw.boolean() ? std::uint32_t{1} << 31U : 0U;
                 return agrees_double(double_sign | (double_biased << 52U) | double_mantissa)
                     && agrees_float(float_sign | (float_biased << 23U) | float_mantissa);
             });
}

// The subnormals, and the band above the last exact integer, where the plain
// form holds the exact integer: 2^53 to 2^80 for a double and 2^24 to 2^40
// for a float.
void test_subnormals_and_wide_integers_agree_with_the_oracle(PropertyPlan const& plan) {
    property(kTest, plan, "a subnormal and a wide integer agree with std::to_chars", RunCount{4000},
             [](Draw& draw) noexcept {
                 std::uint64_t const double_subnormal = draw.integer<std::uint64_t>(0, 0x000FFFFFFFFFFFFFULL);
                 std::uint32_t const float_subnormal = draw.integer<std::uint32_t>(0, 0x007FFFFFU);
                 // The biased exponent 1023 + 53 gives the binade from 2^53 to
                 // 2^54, and 127 + 24 the binade from 2^24 to 2^25.
                 std::uint64_t const double_binade = 1023U + 53U + draw.integer<std::uint64_t>(0, 26);
                 std::uint64_t const double_mantissa = draw.integer<std::uint64_t>(0, 0x000FFFFFFFFFFFFFULL);
                 std::uint32_t const float_binade = 127U + 24U + draw.integer<std::uint32_t>(0, 15);
                 std::uint32_t const float_mantissa = draw.integer<std::uint32_t>(0, 0x007FFFFFU);
                 return agrees_double(double_subnormal) && agrees_float(float_subnormal)
                     && agrees_double((double_binade << 52U) | double_mantissa)
                     && agrees_float((float_binade << 23U) | float_mantissa);
             });
}

// The floats near each power of ten, where the decimal exponent changes,
// and their neighbors.
void test_powers_of_ten_agree_with_the_oracle() {
    for (int power = -323; power <= 308; ++power) {
        std::uint64_t const bits = power_of_ten_bits<double, std::uint64_t>(power);
        for (std::uint64_t step = 0; step < 3U; ++step) {
            expect_double(bits + step);
            expect_double(bits - step);
        }
    }
    for (int power = -45; power <= 38; ++power) {
        std::uint32_t const bits = power_of_ten_bits<float, std::uint32_t>(power);
        for (std::uint32_t step = 0; step < 3U; ++step) {
            expect_float(bits + step);
            expect_float(bits - step);
        }
    }
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& /*test*/, PropertyPlan const& plan) {
    test_edge_values_have_their_texts();
    test_float_mixes_with_other_arguments();
    test_random_bit_patterns_agree_with_the_oracle(plan);
    test_each_binade_agrees_with_the_oracle();
    test_random_mantissa_of_each_binade_agrees_with_the_oracle(plan);
    test_subnormals_and_wide_integers_agree_with_the_oracle(plan);
    test_powers_of_ten_agree_with_the_oracle();
    ::fixy::check::pass(kTest, "test_core_float_format: {} values agree with std::to_chars\n", agreed_values);
    return 0;
}
