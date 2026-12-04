// The compile-time checks of foundation/core/Parse.h.

#include <foundation/core/Parse.h>

#include <foundation/core/Domain.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::parse_checks {

// True when parse<T> reads text to expected.
template <class T>
[[nodiscard]] consteval bool reads(TextView text, T expected) {
    Result<T, ParseError> result = parse<T>(text);
    return result.is_ok() && static_cast<Result<T, ParseError>&&>(result).value_or(T{0}) == expected;
}

// True when parse<T> refuses text with kind at position.
template <class T>
[[nodiscard]] consteval bool refuses(TextView text, ParseErrorKind kind, std::size_t position) {
    Result<T, ParseError> const result = parse<T>(text);
    return result.is_err() && result.err().value_or(ParseError{}) == ParseError{kind, position};
}

// The probe is a variable template and not a concept, because it gates
// nothing: it asks which types parse accepts.
template <class T>
constexpr bool parses_to = requires(TextView text) { parse<T>(text); };

// The gate: each Integer, and no bool, no character type, no Float, no
// long double and no cv-qualified type.
static_assert(parses_to<std::int8_t> && parses_to<std::uint8_t> && parses_to<std::int64_t>);
static_assert(parses_to<std::uint64_t> && !parses_to<bool> && !parses_to<char> && !parses_to<char8_t>);
static_assert(!parses_to<wchar_t> && !parses_to<float> && !parses_to<double> && !parses_to<long double>);
static_assert(!parses_to<int const> && !parses_to<int volatile>);
static_assert(std::is_same_v<decltype(parse<int>(TextView{})), Result<int, ParseError>>);

// The error is a value that a Result takes.
static_assert(ErrorValue<ParseError> && std::is_trivially_copyable_v<ParseError> && sizeof(ParseError) == 16);
static_assert(ParseError{} == ParseError{ParseErrorKind::no_digit, 0});
static_assert(!(ParseError{ParseErrorKind::overflow, 2} == ParseError{ParseErrorKind::overflow, 3}));

// Decimal and hexadecimal values.
static_assert(reads<int>("0", 0) && reads<int>("-0", 0) && reads<int>("007", 7) && reads<int>("-42", -42));
static_assert(reads<std::uint32_t>("0x0", 0U) && reads<std::uint32_t>("0xdeadBEEF", 0xDEADBEEFU));
static_assert(reads<int>("-0x1f", -31) && reads<std::uint64_t>("000000000000000000000000000001", 1U));

// The limits of each width.
static_assert(reads<std::int8_t>("127", 127) && reads<std::int8_t>("-128", -128));
static_assert(reads<std::int8_t>("0x7f", 127) && reads<std::int8_t>("-0x80", -128));
static_assert(reads<std::uint8_t>("255", 255U) && reads<std::uint8_t>("0xFF", 255U));
static_assert(reads<std::int16_t>("32767", 32767) && reads<std::int16_t>("-32768", -32768));
static_assert(reads<std::uint16_t>("65535", 65535U));
static_assert(reads<std::int32_t>("2147483647", max_of<std::int32_t>));
static_assert(reads<std::int32_t>("-2147483648", min_of<std::int32_t>));
static_assert(reads<std::uint32_t>("4294967295", max_of<std::uint32_t>));
static_assert(reads<std::int64_t>("9223372036854775807", max_of<std::int64_t>));
static_assert(reads<std::int64_t>("-9223372036854775808", min_of<std::int64_t>));
static_assert(reads<std::int64_t>("-0x8000000000000000", min_of<std::int64_t>));
static_assert(reads<std::uint64_t>("18446744073709551615", max_of<std::uint64_t>));
static_assert(reads<std::uint64_t>("0xFFFFFFFFFFFFFFFF", max_of<std::uint64_t>));

// One past each limit: the overflow is at the first digit that leaves the
// range.
static_assert(refuses<std::int8_t>("128", ParseErrorKind::overflow, 2));
static_assert(refuses<std::int8_t>("-129", ParseErrorKind::overflow, 3));
static_assert(refuses<std::int8_t>("1280", ParseErrorKind::overflow, 2));
static_assert(refuses<std::int8_t>("0xFF", ParseErrorKind::overflow, 3));
static_assert(refuses<std::int8_t>("-0x81", ParseErrorKind::overflow, 4));
static_assert(refuses<std::uint8_t>("256", ParseErrorKind::overflow, 2));
static_assert(refuses<std::uint8_t>("0x100", ParseErrorKind::overflow, 4));
static_assert(refuses<std::int64_t>("9223372036854775808", ParseErrorKind::overflow, 18));
static_assert(refuses<std::int64_t>("-9223372036854775809", ParseErrorKind::overflow, 19));
static_assert(refuses<std::uint64_t>("18446744073709551616", ParseErrorKind::overflow, 19));
static_assert(refuses<std::uint64_t>("0x10000000000000000", ParseErrorKind::overflow, 18));

// The overflow comes before a later character that is no digit.
static_assert(refuses<std::uint8_t>("999x", ParseErrorKind::overflow, 2));

// A text with no digit.
static_assert(refuses<int>("", ParseErrorKind::no_digit, 0) && refuses<int>(TextView{}, ParseErrorKind::no_digit, 0));
static_assert(refuses<int>("-", ParseErrorKind::no_digit, 1) && refuses<int>("0x", ParseErrorKind::no_digit, 2));
static_assert(refuses<int>("-0x", ParseErrorKind::no_digit, 3) && refuses<unsigned>("", ParseErrorKind::no_digit, 0));

// A character that is no digit, at its position.
static_assert(refuses<int>("0xg", ParseErrorKind::unexpected_character, 2));
static_assert(refuses<int>("0X1", ParseErrorKind::unexpected_character, 1));
static_assert(refuses<int>("00x1", ParseErrorKind::unexpected_character, 2));
static_assert(refuses<int>("+5", ParseErrorKind::unexpected_character, 0));
static_assert(refuses<int>("--5", ParseErrorKind::unexpected_character, 1));
static_assert(refuses<int>(" 5", ParseErrorKind::unexpected_character, 0));
static_assert(refuses<int>("5 ", ParseErrorKind::unexpected_character, 1));
static_assert(refuses<int>("12a", ParseErrorKind::unexpected_character, 2));
static_assert(refuses<int>("0x1g", ParseErrorKind::unexpected_character, 3));
static_assert(refuses<int>("1\x80", ParseErrorKind::unexpected_character, 1));
static_assert(refuses<int>("\xC0", ParseErrorKind::unexpected_character, 0));

// A sign on an unsigned type, also before a zero and before a character
// that is no digit.
static_assert(refuses<unsigned>("-0", ParseErrorKind::sign_on_unsigned, 0));
static_assert(refuses<std::uint8_t>("-5", ParseErrorKind::sign_on_unsigned, 0));
static_assert(refuses<std::uint64_t>("--", ParseErrorKind::sign_on_unsigned, 0));
static_assert(refuses<unsigned>("-", ParseErrorKind::sign_on_unsigned, 0));

// The digits that never leave the range: 99 fits std::int8_t and 999 does
// not, and 15 hexadecimal digits fit std::uint64_t.
static_assert(safe_digits_<std::int8_t, 10U>() == 2 && safe_digits_<std::uint8_t, 10U>() == 2);
static_assert(safe_digits_<std::int16_t, 10U>() == 4 && safe_digits_<std::int32_t, 10U>() == 9);
static_assert(safe_digits_<std::uint32_t, 10U>() == 9 && safe_digits_<std::int64_t, 10U>() == 18);
static_assert(safe_digits_<std::uint64_t, 10U>() == 19 && safe_digits_<std::uint64_t, 16U>() == 15);
static_assert(safe_digits_<std::int64_t, 16U>() == 15 && safe_digits_<std::int8_t, 16U>() == 1);

// The digits of each base.  A to F with the bit 0x20 are a to f, and the
// bytes next to each range are no digit.
static_assert(digit_value_<10U>('0') == 0U && digit_value_<10U>('9') == 9U && digit_value_<10U>('a') == 10U);
static_assert(digit_value_<10U>('/') == 10U && digit_value_<10U>(':') == 10U);
static_assert(digit_value_<16U>('a') == 10U && digit_value_<16U>('F') == 15U && digit_value_<16U>('g') == 16U);
static_assert(digit_value_<16U>('`') == 16U && digit_value_<16U>('@') == 16U && digit_value_<16U>('G') == 16U);
static_assert(digit_value_<16U>('\xE1') == 16U && digit_value_<16U>('\xC1') == 16U);

// The proofs over each input of a domain (foundation/core/Domain.h).
//
// A text of at most eight bytes is one word: byte i of the text is byte i of
// the word, from the low end.  The reference reads the grammar of the
// header comment from the word, with a 64-bit value, so it shares no code
// with parse.  Its twin is the class Reference of
// test/foundation/test_core_parse.cpp, which reads each text of two bytes and
// each text of each 16-bit value at run time.  A constant evaluation of parse
// costs about 240 us, so those domains cost more than 15 s of compile here.
struct PackedText {
    std::uint64_t bytes = 0;
    std::size_t size = 0;
};

[[nodiscard]] consteval char character_at(PackedText text, std::size_t position) noexcept {
    return static_cast<char>((text.bytes >> (8U * position)) & 0xFFU);
}

// The text with one more character at its end.
[[nodiscard]] consteval PackedText with_character(PackedText text, char character) noexcept {
    auto const byte = static_cast<std::uint64_t>(static_cast<unsigned char>(character));
    return PackedText{text.bytes | (byte << (8U * text.size)), text.size + 1};
}

// The value of a digit of base, or base for each other byte.
[[nodiscard]] consteval unsigned reference_digit(char character, unsigned base) noexcept {
    unsigned const code = static_cast<unsigned char>(character);
    if (code >= unsigned{'0'} && code <= unsigned{'9'}) return code - unsigned{'0'};
    if (base == 16U && code >= unsigned{'a'} && code <= unsigned{'f'}) return code - unsigned{'a'} + 10U;
    if (base == 16U && code >= unsigned{'A'} && code <= unsigned{'F'}) return code - unsigned{'A'} + 10U;
    return base;
}

// The value or the error that the grammar gives.
struct Expected {
    bool is_value = false;
    std::int64_t value = 0;
    ParseError error{};
};

// The digits of base from position at.  The magnitude grows with each digit,
// so the first digit that takes it out of the range of T is the overflow.
template <class T>
[[nodiscard]] consteval Expected reference_digits(PackedText text, std::size_t at, unsigned base,
                                                  bool is_negative) noexcept {
    if (at == text.size) return Expected{false, 0, ParseError{ParseErrorKind::no_digit, at}};
    std::int64_t magnitude = 0;
    for (std::size_t position = at; position < text.size; ++position) {
        unsigned const digit = reference_digit(character_at(text, position), base);
        if (digit >= base) return Expected{false, 0, ParseError{ParseErrorKind::unexpected_character, position}};
        magnitude = magnitude * std::int64_t{base} + std::int64_t{digit};
        bool const is_out = is_negative ? -magnitude < std::int64_t{min_of<T>} : magnitude > std::int64_t{max_of<T>};
        if (is_out) return Expected{false, 0, ParseError{ParseErrorKind::overflow, position}};
    }
    return Expected{true, is_negative ? -magnitude : magnitude, ParseError{}};
}

// The reference of parse<T>: a '-' for a signed T, "0x" and hexadecimal
// digits or decimal digits, and nothing else.
template <class T>
[[nodiscard]] consteval Expected reference_parse(PackedText text) noexcept {
    bool const is_negative = text.size > 0 && character_at(text, 0) == '-';
    if (is_negative && min_of<T> == T{0}) return Expected{false, 0, ParseError{ParseErrorKind::sign_on_unsigned, 0}};
    std::size_t const at = is_negative ? 1 : 0;
    bool const is_hex = text.size >= at + 2 && character_at(text, at) == '0' && character_at(text, at + 1) == 'x';
    if (is_hex) return reference_digits<T>(text, at + 2, 16U, is_negative);
    return reference_digits<T>(text, at, 10U, is_negative);
}

// True when the Result of a parse is the value or the error of expected.
template <class T>
[[nodiscard]] consteval bool gives(Result<T, ParseError> result, Expected const& expected) noexcept {
    if (!expected.is_value) return result.is_err() && result.err().value_or(ParseError{}) == expected.error;
    return result.is_ok()
        && std::int64_t{static_cast<Result<T, ParseError>&&>(result).value_or(T{0})} == expected.value;
}

// The FixedText of a packed text, for parse.
[[nodiscard]] consteval FixedText<8> written(PackedText text) noexcept {
    FixedText<8> characters{};
    for (std::size_t position = 0; position < text.size; ++position) {
        if (characters.append(character_at(text, position)).is_err()) return FixedText<8>{};
    }
    return characters;
}

// parse<T> and parse_hex<T> give the result of the reference.
template <class T>
[[nodiscard]] consteval bool parse_agrees(PackedText text) noexcept {
    FixedText<8> const characters = written(text);
    return gives<T>(parse<T>(characters.view()), reference_parse<T>(text));
}

template <class T>
[[nodiscard]] consteval bool parse_hex_agrees(PackedText text) noexcept {
    FixedText<8> const characters = written(text);
    return gives<T>(parse_hex<T>(characters.view()), reference_digits<T>(text, 0, 16U, false));
}

// Each text of one byte, for each type of 8 and 16 bits.
template <class T>
inline constexpr auto parses_each_byte = [](std::uint8_t byte) noexcept {
    return parse_agrees<T>(PackedText{byte, 1}) && parse_hex_agrees<std::make_unsigned_t<T>>(PackedText{byte, 1});
};

constexpr auto each_byte_of_int8 = for_each_value<std::uint8_t, parses_each_byte<std::int8_t>>();
static_assert(each_byte_of_int8.holds(), each_byte_of_int8.report());
constexpr auto each_byte_of_uint8 = for_each_value<std::uint8_t, parses_each_byte<std::uint8_t>>();
static_assert(each_byte_of_uint8.holds(), each_byte_of_uint8.report());
constexpr auto each_byte_of_int16 = for_each_value<std::uint8_t, parses_each_byte<std::int16_t>>();
static_assert(each_byte_of_int16.holds(), each_byte_of_int16.report());
constexpr auto each_byte_of_uint16 = for_each_value<std::uint8_t, parses_each_byte<std::uint16_t>>();
static_assert(each_byte_of_uint16.holds(), each_byte_of_uint16.report());

// The decimal text and the "0x" text of a value, with a '-' before a
// negative value.
template <class T>
[[nodiscard]] consteval PackedText text_of(T value, unsigned base) noexcept {
    PackedText text{};
    std::int64_t const number = value;
    if (number < 0) text = with_character(text, '-');
    if (base == 16U) text = with_character(with_character(text, '0'), 'x');
    std::uint64_t const magnitude = static_cast<std::uint64_t>(number < 0 ? -number : number);
    std::uint64_t scale = 1;
    while (magnitude / scale >= base)
        scale *= base;
    for (; scale != 0; scale /= base) {
        std::uint64_t const digit = magnitude / scale % base;
        text = with_character(text, static_cast<char>(digit < 10U ? '0' + digit : 'a' + digit - 10U));
    }
    return text;
}

// parse<T> reads the decimal text and the "0x" text of each value back to
// the value.  The 16-bit types read back each value at run time.
template <class T>
inline constexpr auto reads_back_each_value = [](T value) noexcept {
    FixedText<8> const decimal = written(text_of(value, 10U));
    FixedText<8> const hex = written(text_of(value, 16U));
    Result<T, ParseError> from_decimal = parse<T>(decimal.view());
    Result<T, ParseError> from_hex = parse<T>(hex.view());
    return from_decimal.is_ok() && static_cast<Result<T, ParseError>&&>(from_decimal).value_or(T{0}) == value
        && from_hex.is_ok() && static_cast<Result<T, ParseError>&&>(from_hex).value_or(T{0}) == value;
};

constexpr auto each_int8_reads_back = for_each_value<std::int8_t, reads_back_each_value<std::int8_t>>();
static_assert(each_int8_reads_back.holds(), each_int8_reads_back.report());
constexpr auto each_uint8_reads_back = for_each_value<std::uint8_t, reads_back_each_value<std::uint8_t>>();
static_assert(each_uint8_reads_back.holds(), each_uint8_reads_back.report());

// The edges of the 16-bit types: the first value of each count of digits,
// and one past each limit.
static_assert(reads<std::int16_t>("9999", 9999) && reads<std::int16_t>("10000", 10000));
static_assert(reads<std::int16_t>("-9999", -9999) && reads<std::int16_t>("-10000", -10000));
static_assert(reads<std::int16_t>("0x7fff", 32767) && reads<std::int16_t>("-0x8000", -32768));
static_assert(reads<std::int16_t>("0xfff", 4095) && reads<std::int16_t>("0x1000", 4096));
static_assert(reads<std::uint16_t>("0xffff", 65535U) && reads<std::uint16_t>("0x1000", 4096U));
static_assert(refuses<std::int16_t>("32768", ParseErrorKind::overflow, 4));
static_assert(refuses<std::int16_t>("-32769", ParseErrorKind::overflow, 5));
static_assert(refuses<std::int16_t>("0x8000", ParseErrorKind::overflow, 5));
static_assert(refuses<std::uint16_t>("65536", ParseErrorKind::overflow, 4));
static_assert(refuses<std::uint16_t>("0x10000", ParseErrorKind::overflow, 6));

// digit_value_ of each byte is the reference digit.
inline constexpr auto digit_of_each_byte = [](std::uint8_t byte) noexcept {
    auto const character = static_cast<char>(byte);
    return digit_value_<10U>(character) == reference_digit(character, 10U)
        && digit_value_<16U>(character) == reference_digit(character, 16U);
};
constexpr auto each_digit = for_each_value<std::uint8_t, digit_of_each_byte>();
static_assert(each_digit.holds(), each_digit.report());

}  // namespace foundation::core::detail::parse_checks
