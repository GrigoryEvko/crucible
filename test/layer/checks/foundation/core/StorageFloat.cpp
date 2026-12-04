// The compile-time checks of foundation/core/StorageFloat.h.  Each conversion
// is constexpr, so each boundary case of each format holds at compile time:
// the ties at the overflow and at the subnormals, the infinities, and the
// NaN rule of each direction.

#include <foundation/core/StorageFloat.h>

#include <foundation/core/Domain.h>
#include <foundation/core/Scalar.h>

#include <concepts>
#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::storage_float_checks {

[[nodiscard]] consteval std::uint32_t widen_f16(std::uint16_t word) {
    return bit_cast<std::uint32_t>(widen<float>(f16::from_bits(word)));
}

[[nodiscard]] consteval std::uint32_t widen_bf16(std::uint16_t word) {
    return bit_cast<std::uint32_t>(widen<float>(bf16::from_bits(word)));
}

[[nodiscard]] consteval std::uint32_t widen_e4m3(std::uint8_t word) {
    return bit_cast<std::uint32_t>(widen<float>(fp8_e4m3::from_bits(word)));
}

[[nodiscard]] consteval std::uint32_t widen_e5m2(std::uint8_t word) {
    return bit_cast<std::uint32_t>(widen<float>(fp8_e5m2::from_bits(word)));
}

template <class T>
[[nodiscard]] consteval std::uint64_t widen_wide(typename T::Word word) {
    return bit_cast<std::uint64_t>(widen<double>(T::from_bits(word)));
}

template <class To>
[[nodiscard]] consteval typename To::Word nonsaturating(std::uint32_t bits) {
    return round_nonsaturating<To>(bit_cast<float>(bits)).raw();
}

template <class To>
[[nodiscard]] consteval typename To::Word saturating(std::uint32_t bits) {
    return round_saturating<To>(bit_cast<float>(bits)).raw();
}

// The four types hold their bits and nothing else.  Each bit pattern is a
// value, so bit_cast reads one from bytes.
static_assert(sizeof(f16) == 2 && sizeof(bf16) == 2 && sizeof(fp8_e4m3) == 1 && sizeof(fp8_e5m2) == 1);
static_assert(alignof(f16) == 2 && alignof(fp8_e4m3) == 1);
static_assert(std::is_trivially_copyable_v<f16> && std::is_trivially_copyable_v<fp8_e5m2>);
static_assert(BitValid<f16> && BitValid<bf16> && BitValid<fp8_e4m3> && BitValid<fp8_e5m2>);
static_assert(DecodableFrom<f16, std::uint16_t> && DecodableFrom<fp8_e4m3, std::uint8_t>);
static_assert(f16{}.raw() == 0 && fp8_e5m2{}.raw() == 0);
static_assert(StorageFloat<f16> && StorageFloat<fp8_e5m2> && !StorageFloat<float> && !StorageFloat<std::uint16_t>);

// No implicit conversion, no constructor from a word, no compare and no
// arithmetic.
static_assert(!std::is_convertible_v<float, f16> && !std::is_convertible_v<f16, float>);
static_assert(!std::is_constructible_v<f16, std::uint16_t> && !std::is_constructible_v<bf16, float>);
static_assert(!std::equality_comparable<f16> && !std::equality_comparable<fp8_e4m3>);
template <class T>
concept Adds = requires(T value) { value + value; };
static_assert(!Adds<f16> && !Adds<bf16> && !Adds<fp8_e4m3> && !Adds<fp8_e5m2>);

// A round takes a float only, because a double would round two times.  The
// fixture neg_core_storage_float_round_double shows the refusal of a double.

// The widen of f16.  A subnormal becomes a normal binary32, and a signaling
// NaN becomes quiet with its payload.
static_assert(widen_f16(0x0000) == 0x00000000u && widen_f16(0x8000) == 0x80000000u);
static_assert(widen_f16(0x3C00) == 0x3F800000u && widen_f16(0xC000) == 0xC0000000u);
static_assert(widen_f16(0x0001) == 0x33800000u && widen_f16(0x03FF) == 0x387FC000u);
static_assert(widen_f16(0x0400) == 0x38800000u && widen_f16(0x7BFF) == 0x477FE000u);
static_assert(widen_f16(0x7C00) == 0x7F800000u && widen_f16(0xFC00) == 0xFF800000u);
static_assert(widen_f16(0x7C01) == 0x7FC02000u && widen_f16(0xFE00) == 0xFFC00000u && widen_f16(0x7FFF) == 0x7FFFE000u);

// The widen of bf16 is the shift, so a signaling NaN stays signaling.
static_assert(widen_bf16(0x3F80) == 0x3F800000u && widen_bf16(0x0001) == 0x00010000u);
static_assert(widen_bf16(0x7F7F) == 0x7F7F0000u && widen_bf16(0xFF80) == 0xFF800000u);
static_assert(widen_bf16(0x7F81) == 0x7F810000u && widen_bf16(0xFFC1) == 0xFFC10000u);

// The widen of fp8_e4m3: 448 is the highest value, each code of the top
// exponent other than S.1111.111 is a number, and the NaN keeps its sign.
static_assert(widen_e4m3(0x7E) == 0x43E00000u && widen_e4m3(0x78) == 0x43800000u && widen_e4m3(0xFE) == 0xC3E00000u);
static_assert(widen_e4m3(0x01) == 0x3B000000u && widen_e4m3(0x07) == 0x3C600000u && widen_e4m3(0x08) == 0x3C800000u);
static_assert(widen_e4m3(0x7F) == 0x7FF00000u && widen_e4m3(0xFF) == 0xFFF00000u && widen_e4m3(0x80) == 0x80000000u);

// The widen of fp8_e5m2: the top byte of an f16.
static_assert(widen_e5m2(0x7B) == 0x47600000u && widen_e5m2(0x7C) == 0x7F800000u && widen_e5m2(0xFC) == 0xFF800000u);
static_assert(widen_e5m2(0x7D) == 0x7FE00000u && widen_e5m2(0x7E) == 0x7FC00000u && widen_e5m2(0x7F) == 0x7FE00000u);
static_assert(widen_e5m2(0x01) == 0x37800000u && widen_e5m2(0x04) == 0x38800000u && widen_e5m2(0x3C) == 0x3F800000u);

// The widen to double keeps a subnormal of bf16 and a signaling NaN.
static_assert(widen_wide<f16>(0x3C00) == 0x3FF0000000000000u && widen_wide<bf16>(0x0001) == 0x37A0000000000000u);
static_assert(widen_wide<bf16>(0x8001) == 0xB7A0000000000000u && widen_wide<bf16>(0x7F81) == 0x7FF0200000000000u);
static_assert(widen_wide<fp8_e4m3>(0x7E) == 0x407C000000000000u && widen_wide<fp8_e5m2>(0x7B) == 0x40EC000000000000u);

// The round of f16.  65520 is the tie of the highest value and 65536, and the
// highest code is odd, so the tie overflows.  2^-25 is the tie of 0 and the
// lowest subnormal, and it rounds to 0.
static_assert(nonsaturating<f16>(0x477FE000u) == 0x7BFF && nonsaturating<f16>(0x477FEFFFu) == 0x7BFF);
static_assert(nonsaturating<f16>(0x477FF000u) == 0x7C00 && saturating<f16>(0x477FF000u) == 0x7BFF);
static_assert(nonsaturating<f16>(0x7F800000u) == 0x7C00 && saturating<f16>(0xFF800000u) == 0xFBFF);
static_assert(nonsaturating<f16>(0x7F7FFFFFu) == 0x7C00 && saturating<f16>(0x7F7FFFFFu) == 0x7BFF);
static_assert(nonsaturating<f16>(0x33000000u) == 0x0000 && nonsaturating<f16>(0x33000001u) == 0x0001);
static_assert(nonsaturating<f16>(0xB3000000u) == 0x8000 && nonsaturating<f16>(0x00000001u) == 0x0000);
static_assert(nonsaturating<f16>(0x33C00000u) == 0x0002 && nonsaturating<f16>(0x34200000u) == 0x0002);
static_assert(nonsaturating<f16>(0x387FE000u) == 0x0400 && nonsaturating<f16>(0x387FDFFFu) == 0x03FF);
static_assert(nonsaturating<f16>(0x3F801000u) == 0x3C00 && nonsaturating<f16>(0x3F803000u) == 0x3C02);
// A NaN keeps its sign and the top ten bits of its significand, with the
// quiet bit set.
static_assert(nonsaturating<f16>(0x7FC12345u) == 0x7E09 && nonsaturating<f16>(0x7F800001u) == 0x7E00);
static_assert(nonsaturating<f16>(0xFFC00000u) == 0xFE00 && saturating<f16>(0x7FFFFFFFu) == 0x7FFF);

// The round of bf16 adds the bias to the low 16 bits, but a NaN comes
// first: 0x7FFFFFFF would carry into the sign bit.
static_assert(nonsaturating<bf16>(0x3F808000u) == 0x3F80 && nonsaturating<bf16>(0x3F818000u) == 0x3F82);
static_assert(nonsaturating<bf16>(0x3F808001u) == 0x3F81 && nonsaturating<bf16>(0x00018000u) == 0x0002);
static_assert(nonsaturating<bf16>(0x00012345u) == 0x0001 && nonsaturating<bf16>(0x00008000u) == 0x0000);
static_assert(nonsaturating<bf16>(0x7F7F8000u) == 0x7F80 && saturating<bf16>(0x7F7F8000u) == 0x7F7F);
static_assert(nonsaturating<bf16>(0x7F7F7FFFu) == 0x7F7F && saturating<bf16>(0xFF800000u) == 0xFF7F);
static_assert(nonsaturating<bf16>(0x7FFFFFFFu) == 0x7FFF && nonsaturating<bf16>(0xFFFFFFFFu) == 0xFFFF);
static_assert(nonsaturating<bf16>(0x7F800001u) == 0x7FC0 && nonsaturating<bf16>(0xFFA00000u) == 0xFFE0);

// The round of fp8_e4m3.  464 is the tie of 448 and 480, and the highest
// code 0x7E is even, so 464 stays at 448.  Above 464 is an overflow: a NaN
// with no saturation, and 448 with it.  An infinity overflows too.
static_assert(nonsaturating<fp8_e4m3>(0x43E00000u) == 0x7E && nonsaturating<fp8_e4m3>(0x43E80000u) == 0x7E);
static_assert(saturating<fp8_e4m3>(0x43E80000u) == 0x7E && nonsaturating<fp8_e4m3>(0x43E80001u) == 0x7F);
static_assert(saturating<fp8_e4m3>(0x43E80001u) == 0x7E && nonsaturating<fp8_e4m3>(0xC3F00000u) == 0xFF);
static_assert(nonsaturating<fp8_e4m3>(0x7F800000u) == 0x7F && saturating<fp8_e4m3>(0x7F800000u) == 0x7E);
static_assert(nonsaturating<fp8_e4m3>(0xFF800000u) == 0xFF && saturating<fp8_e4m3>(0xFF800000u) == 0xFE);
static_assert(nonsaturating<fp8_e4m3>(0x7FC00000u) == 0x7F && saturating<fp8_e4m3>(0xFF800001u) == 0xFF);
// 2^-10 is the tie of 0 and the lowest subnormal 2^-9, and 1.5 * 2^-9 is the
// tie of the subnormals 1 and 2.
static_assert(nonsaturating<fp8_e4m3>(0x3A800000u) == 0x00 && nonsaturating<fp8_e4m3>(0x3A800001u) == 0x01);
static_assert(nonsaturating<fp8_e4m3>(0x3B400000u) == 0x02 && nonsaturating<fp8_e4m3>(0x3C700000u) == 0x08);
static_assert(nonsaturating<fp8_e4m3>(0x3F880000u) == 0x38 && nonsaturating<fp8_e4m3>(0x3F980000u) == 0x3A);

// The round of fp8_e5m2.  61440 is the tie of 57344 and 65536, and the
// highest code 0x7B is odd, so the tie overflows.
static_assert(nonsaturating<fp8_e5m2>(0x47600000u) == 0x7B && nonsaturating<fp8_e5m2>(0x476FFFFFu) == 0x7B);
static_assert(nonsaturating<fp8_e5m2>(0x47700000u) == 0x7C && saturating<fp8_e5m2>(0x47700000u) == 0x7B);
static_assert(nonsaturating<fp8_e5m2>(0xFF800000u) == 0xFC && saturating<fp8_e5m2>(0xFF800000u) == 0xFB);
static_assert(nonsaturating<fp8_e5m2>(0x37000000u) == 0x00 && nonsaturating<fp8_e5m2>(0x37000001u) == 0x01);
static_assert(nonsaturating<fp8_e5m2>(0x7FC00000u) == 0x7E && nonsaturating<fp8_e5m2>(0x7FE00000u) == 0x7F);
static_assert(nonsaturating<fp8_e5m2>(0xFF800001u) == 0xFE && saturating<fp8_e5m2>(0x7FFFFFFFu) == 0x7F);

// The proofs over each code (foundation/core/Domain.h).
//
// reference_widen reads the sign, the exponent field and the trailing field
// of a code, and computes the value in float by products of powers of two,
// each exact.  A NaN of bf16 is the upper half of a binary32, and a NaN of
// each other format is the quiet NaN with its trailing field at the top of
// the significand, by the rule of the header comment.  Its twin is
// reference_widen of test/fixy/test_core_storage_float.cpp, which reads each
// code of f16 and bf16 at run time: those domains cost more than 3 s of
// compile here, so this file reads the 8-bit formats and some rows of f16
// and bf16.
template <class Format>
[[nodiscard]] consteval std::uint32_t reference_widen(std::uint32_t code) noexcept {
    constexpr int trailing_bits = Format::trailing_bits;
    constexpr int exponent_bits = Format::exponent_bits;
    constexpr int bias = (1 << (exponent_bits - 1)) - 1;
    constexpr std::uint32_t top_field = (std::uint32_t{1} << exponent_bits) - 1;
    constexpr std::uint32_t trailing_mask = (std::uint32_t{1} << trailing_bits) - 1;
    std::uint32_t const sign = ((code >> (exponent_bits + trailing_bits)) & 1U) << 31;
    std::uint32_t const field = (code >> trailing_bits) & top_field;
    std::uint32_t const trailing = code & trailing_mask;
    bool const is_nan =
        Format::has_infinity ? field == top_field && trailing != 0 : field == top_field && trailing == trailing_mask;
    if (is_nan && Format::is_upper_half_of_binary32) return code << 16;
    if (is_nan) return sign | 0x7FC00000U | (trailing << (23 - trailing_bits));
    if (Format::has_infinity && field == top_field) return sign | 0x7F800000U;
    std::uint32_t const significand = field == 0 ? trailing : trailing | (trailing_mask + 1);
    int const exponent = (field == 0 ? 1 : static_cast<int>(field)) - bias - trailing_bits;
    auto value = static_cast<float>(significand);
    for (int step = 0; step < exponent; ++step)
        value *= 2.0F;
    for (int step = exponent; step < 0; ++step)
        value *= 0.5F;
    return sign | bit_cast<std::uint32_t>(value);
}

// The code that a round of each mode gives back for the widen of a code: the
// code itself, the quiet form of a NaN with the same payload, and for the
// saturating mode the highest code with its sign for an infinity.
template <class T, Saturation Mode>
[[nodiscard]] consteval std::uint32_t back_of(typename T::Word word) noexcept {
    using Format = typename T::FormatType;
    using Facts = StorageFacts<Format>;
    std::uint32_t const magnitude = word & Facts::magnitude_mask;
    std::uint32_t const sign = std::uint32_t{word} & ~Facts::magnitude_mask;
    if (Format::has_infinity && is_nan_code<Format>(magnitude)) return word | Facts::quiet_bit;
    if (Format::has_infinity && magnitude == Facts::overflow && Mode == Saturation::saturating) {
        return sign | Facts::highest;
    }
    return word;
}

// The round of the midpoint of the code and the next code of its sign,
// below it and above it: the code of the two with an even last bit, the
// code, and the next code.  The midpoint needs two bits more than the
// format, so float holds it, and the two floats next to it have its bits
// less one and plus one.  The midpoint is the low value plus half the
// distance: the sum of two values of the top binade of bf16 passes the
// highest float.
template <class T>
[[nodiscard]] consteval bool rounds_at_midpoint(typename T::Word word) noexcept {
    using Word = typename T::Word;
    using Facts = StorageFacts<typename T::FormatType>;
    std::uint32_t const magnitude = word & Facts::magnitude_mask;
    std::uint32_t const word_sign = std::uint32_t{word} & ~Facts::magnitude_mask;
    std::uint32_t const float_sign = word_sign == 0 ? 0U : 0x80000000U;
    float const low = widen<float>(T::from_bits(static_cast<Word>(magnitude)));
    float const high = widen<float>(T::from_bits(static_cast<Word>(magnitude + 1)));
    std::uint32_t const middle = bit_cast<std::uint32_t>(low + (high - low) * 0.5F);
    auto const round_of = [float_sign](std::uint32_t bits) noexcept {
        return std::uint32_t{nonsaturating<T>(bits | float_sign)};
    };
    std::uint32_t const even = (magnitude & 1U) == 0 ? magnitude : magnitude + 1;
    return round_of(middle) == (even | word_sign) && round_of(middle - 1) == (magnitude | word_sign)
        && round_of(middle + 1) == ((magnitude + 1) | word_sign);
}

// Each property of one code: the widen to float against the reference, the
// widen to double against the widen to float, the round of each mode back
// to the code, and the rounds at the midpoint to the next code.
template <class T>
[[nodiscard]] consteval bool holds_at_code(typename T::Word word) noexcept {
    using Facts = StorageFacts<typename T::FormatType>;
    T const value = T::from_bits(word);
    std::uint32_t const bits = bit_cast<std::uint32_t>(widen<float>(value));
    bool const is_nan = (bits & 0x7FFFFFFFU) > 0x7F800000U;
    std::uint64_t const expected_wide =
        is_nan ? (std::uint64_t{bits >> 31} << 63) | 0x7FF0000000000000U | (std::uint64_t{bits & 0x007FFFFFU} << 29)
               : bit_cast<std::uint64_t>(static_cast<double>(bit_cast<float>(bits)));
    bool const has_next = (word & Facts::magnitude_mask) < Facts::highest;
    return bits == reference_widen<typename T::FormatType>(word) && widen_wide<T>(word) == expected_wide
        && std::uint32_t{nonsaturating<T>(bits)} == back_of<T, Saturation::nonsaturating>(word)
        && std::uint32_t{saturating<T>(bits)} == back_of<T, Saturation::saturating>(word)
        && (!has_next || rounds_at_midpoint<T>(word));
}

template <class T>
inline constexpr auto holds_at_each_byte_code = [](std::uint8_t word) noexcept { return holds_at_code<T>(word); };

constexpr auto each_e4m3_code = for_each_value<std::uint8_t, holds_at_each_byte_code<fp8_e4m3>>();
static_assert(each_e4m3_code.holds(), each_e4m3_code.report());
constexpr auto each_e5m2_code = for_each_value<std::uint8_t, holds_at_each_byte_code<fp8_e5m2>>();
static_assert(each_e5m2_code.holds(), each_e5m2_code.report());

// The codes of f16 and bf16 with a high byte of High and of High with the
// sign, and each low byte: the zero and the subnormals, the binade of 1, the
// top binade, and for f16 the infinity and the NaNs.
template <class T, unsigned High>
inline constexpr auto holds_at_each_low_byte = [](std::uint8_t low) noexcept {
    return holds_at_code<T>(static_cast<std::uint16_t>((High << 8) | low))
        && holds_at_code<T>(static_cast<std::uint16_t>(((High | 0x80U) << 8) | low));
};
constexpr auto f16_subnormals = for_each_value<std::uint8_t, holds_at_each_low_byte<f16, 0x00>>();
static_assert(f16_subnormals.holds(), f16_subnormals.report());
constexpr auto f16_near_one = for_each_value<std::uint8_t, holds_at_each_low_byte<f16, 0x3C>>();
static_assert(f16_near_one.holds(), f16_near_one.report());
constexpr auto f16_top = for_each_value<std::uint8_t, holds_at_each_low_byte<f16, 0x7B>>();
static_assert(f16_top.holds(), f16_top.report());
constexpr auto f16_specials = for_each_value<std::uint8_t, holds_at_each_low_byte<f16, 0x7C>>();
static_assert(f16_specials.holds(), f16_specials.report());
constexpr auto bf16_subnormals = for_each_value<std::uint8_t, holds_at_each_low_byte<bf16, 0x00>>();
static_assert(bf16_subnormals.holds(), bf16_subnormals.report());
constexpr auto bf16_near_one = for_each_value<std::uint8_t, holds_at_each_low_byte<bf16, 0x3F>>();
static_assert(bf16_near_one.holds(), bf16_near_one.report());
constexpr auto bf16_top = for_each_value<std::uint8_t, holds_at_each_low_byte<bf16, 0x7F>>();
static_assert(bf16_top.holds(), bf16_top.report());

}  // namespace foundation::core::detail::storage_float_checks
