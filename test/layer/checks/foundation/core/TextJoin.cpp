// The compile-time checks of foundation/core/TextJoin.h.

#include <foundation/core/TextJoin.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace detail::text_join_checks {

// The bound of a literal is its length, and a parameter of a larger bound
// takes a shorter literal.
static_assert(TextLiteral{"objects/"}.capacity == 8);
static_assert(TextLiteral<4>{"ab"}.size() == 2);
static_assert(std::is_convertible_v<char const (&)[3], TextLiteral<4>>);
static_assert(!std::is_convertible_v<char const (&)[6], TextLiteral<4>>);
static_assert(!std::is_convertible_v<char const*, TextLiteral<4>>);
static_assert(std::is_convertible_v<TextLiteral<2>, TextLiteral<4>>);
static_assert(!std::is_convertible_v<TextLiteral<4>, TextLiteral<2>>);

// The bound of a decimal text holds the digits of the largest magnitude and
// the sign of a signed type.
static_assert(DecimalText<std::uint8_t>::capacity == 3);
static_assert(DecimalText<std::int8_t>::capacity == 4);
static_assert(DecimalText<std::uint32_t>::capacity == 10);
static_assert(DecimalText<std::int32_t>::capacity == 11);
static_assert(DecimalText<std::uint64_t>::capacity == 20);
static_assert(DecimalText<std::int64_t>::capacity == 20);

// The set of parts is closed: a TextView and a pointer are no part.
static_assert(TextPart<TextLiteral<3>> && TextPart<HexText<2>> && TextPart<DecimalText<int>>);
static_assert(TextPart<FixedText<16>> && !ZeroFreeTextPart<FixedText<16>>);
static_assert(!TextPart<TextView> && !TextPart<char const*> && !TextPart<int>);

// The sum of the bounds takes each bound from the room that is left.
static_assert((TextBoundSum{} + TextBoundSum{2} + TextBoundSum{2}).fits(4));
static_assert(!(TextBoundSum{2} + TextBoundSum{3}).fits(4) && TextBoundSum{}.fits(0));
static_assert(!(TextBoundSum{~std::size_t{0}} + TextBoundSum{4}).fits(static_cast<std::size_t>(__PTRDIFF_MAX__)));

// A join writes each part in order, and a join of each bound fits.
constexpr FixedText<8> hex_join = join_text<8>(TextLiteral{"ab"}, HexText<2>{0xfe}, TextLiteral{"/"});
static_assert(hex_join.view() == TextView{"abfe/"});
constexpr FixedText<20> least_join = join_text<20>(DecimalText{std::int64_t{-9223372036854775807 - 1}});
static_assert(least_join.view() == TextView{"-9223372036854775808"});
constexpr FixedText<20> largest_join = join_text<20>(DecimalText{~std::uint64_t{0}});
static_assert(largest_join.view() == TextView{"18446744073709551615"});
constexpr FixedText<3> zero_join = join_text<3>(DecimalText{std::uint8_t{0}});
static_assert(zero_join.view() == TextView{"0"});
constexpr FixedText<4> byte_join = join_text<4>(DecimalText{std::int8_t{-128}});
static_assert(byte_join.view() == TextView{"-128"});
constexpr FixedText<3> inner_join = join_text<3>(TextLiteral{"abc"});
constexpr FixedText<6> outer_join = join_text<6>(inner_join, TextLiteral{"de"});
static_assert(outer_join.view() == TextView{"abcde"});

}  // namespace detail::text_join_checks

}  // namespace foundation::core
