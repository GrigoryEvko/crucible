#pragma once

// The join of text parts of a bounded length into a FixedText, with the
// proof of the capacity at compile time.
//
//   TextLiteral<Max>      a string literal of at most Max characters
//   HexText<Digits>       the low Digits hexadecimal digits of a value
//   DecimalText<T>        the decimal digits of an integer of the type T
//   join_text<Capacity>(parts...)
//                         a FixedText<Capacity> that holds the characters of
//                         each part, one part after the other
//
// Each part has a bound in its type: its capacity, the most characters that
// it gives, as the capacity of a FixedText.  The constraint of join_text is the
// sum of the bounds against Capacity, which the compiler evaluates through a
// class that is no template, so no unit can specialize what the constraint
// reads.  So the write has
// no check of room and no Result, and a sum past the capacity stops the build
// with the reason.  A TextView has no bound in its type, so it is no part: a
// text that a program builds is a FixedText, and a text of the build is a
// TextLiteral.
//
// The set of parts is closed.  Each concept below asks that the type is the
// class of the counts that it states, as HexDigits of
// foundation/core/Report.h does, so no class of a caller passes for a part.
// foundation/os/PathText.h joins a path with the same parts, a PathText
// among them, and refuses a FixedText, which can hold a zero byte.

#include <foundation/core/Number.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

// A string literal of at most Max characters.  The constructor is consteval,
// so a pointer of the run time cannot reach it, and a literal with a zero
// before its end, or with more than Max characters, stops the build.  The
// deduction from a literal gives Max as the length of the literal.  A
// parameter of the type TextLiteral<Max> takes each literal that fits Max.
template <std::size_t Max>
    requires(Max <= static_cast<std::size_t>(__PTRDIFF_MAX__))
class TextLiteral {
    TextView text_{};

    template <std::size_t Other>
        requires(Other <= static_cast<std::size_t>(__PTRDIFF_MAX__))
    friend class TextLiteral;

public:
    // The most characters of the literal.
    static constexpr std::size_t capacity = Max;

    // The empty literal.
    constexpr TextLiteral() noexcept = default;

    template <std::size_t Length>
        requires(Length >= 1 && Length - 1 <= Max)
    consteval TextLiteral(char const (&literal)[Length]) noexcept : text_{literal} {}

    // A literal of a smaller bound fits this bound, with no check.
    template <std::size_t Other>
        requires(Other < Max)
    constexpr TextLiteral(TextLiteral<Other> const& narrower) noexcept : text_{narrower.text_} {}

    [[nodiscard]] constexpr std::size_t size() const noexcept {
        std::size_t const count = text_.size();
        [[assume(count <= Max)]];
        return count;
    }

    // The characters of the literal, which has static storage.
    [[nodiscard]] constexpr TextView view() const noexcept { return text_; }
};

template <std::size_t Length>
TextLiteral(char const (&)[Length]) -> TextLiteral<Length - 1>;

// The low Digits hexadecimal digits of a value, the most significant first,
// in lower case and with the zeros that lead, as append_hex of
// foundation/core/Text.h writes them.
template <std::size_t Digits>
    requires(Digits >= 1 && Digits <= 16)
class HexText {
    std::uint64_t value_ = 0;

public:
    // The count of the digits.
    static constexpr std::size_t capacity = Digits;

    constexpr explicit HexText(std::uint64_t value) noexcept : value_{value} {}

    [[nodiscard]] constexpr std::uint64_t get() const noexcept { return value_; }
};

namespace detail {

// The count of the decimal digits of magnitude: 1 for zero.  Complexity: one
// division for each digit.
[[nodiscard]] constexpr std::size_t decimal_digit_count_(std::uint64_t magnitude) noexcept {
    std::size_t count = 1;
    while (magnitude >= 10) {
        magnitude /= 10;
        ++count;
    }
    return count;
}

// The magnitude of a value as an unsigned word: the low bits of the value for
// a value that is not negative, and the bits of its negation for a negative
// value, which holds also for the least value of a signed type.
template <Integer T>
[[nodiscard]] constexpr std::uint64_t decimal_magnitude_(T value) noexcept {
    std::uint64_t const bits = static_cast<std::uint64_t>(value);
    if constexpr (std::is_signed_v<T>) {
        if (value < 0) return std::uint64_t{0} - bits;
    }
    return bits;
}

// The most characters of the decimal text of a value of T: the digits of the
// largest magnitude, and the minus sign of a signed type.  The largest
// magnitude of a signed type is the magnitude of its least value.
template <Integer T>
    requires(sizeof(T) <= sizeof(std::uint64_t))
[[nodiscard]] consteval std::size_t decimal_text_max_() noexcept {
    constexpr std::size_t bits = sizeof(T) * 8;
    if constexpr (std::is_signed_v<T>) {
        return 1 + decimal_digit_count_(std::uint64_t{1} << (bits - 1));
    } else if constexpr (bits == 64) {
        return decimal_digit_count_(~std::uint64_t{0});
    } else {
        return decimal_digit_count_((std::uint64_t{1} << bits) - 1);
    }
}

}  // namespace detail

// The decimal digits of an integer of at most 64 bits, with no zero before a
// digit, and with a minus sign before the digits of a negative value.
template <Integer T>
    requires(sizeof(T) <= sizeof(std::uint64_t))
class DecimalText {
    T value_{};

public:
    using value_type = T;
    // The most characters of the text of a value of T.
    static constexpr std::size_t capacity = detail::decimal_text_max_<T>();

    constexpr explicit DecimalText(T value) noexcept : value_{value} {}

    [[nodiscard]] constexpr T get() const noexcept { return value_; }
};

template <Integer T>
    requires(sizeof(T) <= sizeof(std::uint64_t))
DecimalText(T) -> DecimalText<T>;

// The parts of a join.  Each concept asks that the type is the class of its
// own counts, so only the classes of this header and FixedText pass.
template <class Part>
concept IsTextLiteral = requires { requires std::is_same_v<Part, TextLiteral<Part::capacity>>; };

template <class Part>
concept IsHexText = requires { requires std::is_same_v<Part, HexText<Part::capacity>>; };

template <class Part>
concept IsDecimalText = requires { requires std::is_same_v<Part, DecimalText<typename Part::value_type>>; };

template <class Part>
concept IsFixedText = requires { requires std::is_same_v<Part, FixedText<Part::capacity>>; };

// A part whose characters hold no zero byte: a literal (its constructor
// refuses a zero before its end), and the digits.  A path takes only such
// parts and other paths.
template <class Part>
concept ZeroFreeTextPart = IsTextLiteral<Part> || IsHexText<Part> || IsDecimalText<Part>;

// A part of join_text: a zero-free part, or a FixedText.
template <class Part>
concept TextPart = ZeroFreeTextPart<Part> || IsFixedText<Part>;

namespace detail {

// The sum of the bounds of the parts of a join.  The constraint of a join
// folds the parts with operator+ and asks fits(Capacity).  The sum stops at
// the largest count, so it cannot wrap, and a stopped sum fits no capacity,
// because each capacity is at most __PTRDIFF_MAX__.  The class and its
// operations are no template, so no unit can specialize what the constraint
// reads.  It runs at compile time only.
class TextBoundSum final {
    std::size_t sum_ = 0;

public:
    constexpr TextBoundSum() noexcept = default;
    constexpr explicit TextBoundSum(std::size_t bound) noexcept : sum_{bound} {}

    [[nodiscard]] friend consteval TextBoundSum operator+(TextBoundSum left, TextBoundSum right) noexcept {
        std::size_t const room = ~std::size_t{0} - left.sum_;
        return TextBoundSum{right.sum_ > room ? ~std::size_t{0} : left.sum_ + right.sum_};
    }

    [[nodiscard]] consteval bool fits(std::size_t capacity) const noexcept { return sum_ <= capacity; }
};

// Writes the decimal text of value at out, and gives its count of
// characters.  Complexity: two divisions for each digit.
template <Integer T>
    requires(sizeof(T) <= sizeof(std::uint64_t))
constexpr std::size_t put_decimal_text_(T value, char* out) noexcept {
    std::uint64_t magnitude = decimal_magnitude_(value);
    std::size_t count = 0;
    if constexpr (std::is_signed_v<T>) {
        if (value < 0) {
            out[0] = '-';
            count = 1;
        }
    }
    std::size_t const digits = decimal_digit_count_(magnitude);
    for (std::size_t index = digits; index != 0; --index) {
        out[count + index - 1] = static_cast<char>('0' + magnitude % 10);
        magnitude /= 10;
    }
    count += digits;
    [[assume(count <= DecimalText<T>::capacity)]];
    return count;
}

// Writes the characters of part at out, and gives their count, which is at
// most the bound of the part.  The caller proved the room.
template <TextPart Part>
constexpr std::size_t put_text_part_(char* out, Part const& part) noexcept {
    if constexpr (IsHexText<Part>) {
        put_hex_digits_(part.get(), Part::capacity, out);
        return Part::capacity;
    } else if constexpr (IsDecimalText<Part>) {
        return put_decimal_text_(part.get(), out);
    } else {
        constexpr std::size_t bound = Part::capacity;
        TextView const text = part.view();
        char const* const first = text_first_(text);
        std::size_t const count = text.size();
        [[assume(count <= bound)]];
        for (std::size_t index = 0; index < count; ++index) {
            out[index] = first[index];
        }
        return count;
    }
}

}  // namespace detail

// A FixedText<Capacity> that holds the characters of each part, in the order
// of the parts.  The constraint proves at compile time that the bounds of
// the parts fit Capacity, so the join has no check and no Result.
// Complexity: one store for each character.
template <std::size_t Capacity, TextPart... Parts>
    requires((detail::TextBoundSum{} + ... + detail::TextBoundSum{Parts::capacity}).fits(Capacity))
[[nodiscard]] constexpr FixedText<Capacity> join_text(Parts const&... parts) noexcept {
    FixedText<Capacity> text{};
    char* const out = detail::text_bytes_(text);
    std::size_t size = 0;
    ((size += detail::put_text_part_(out + size, parts)), ...);
    [[assume(size <= Capacity)]];
    detail::text_resize_(text, size);
    return text;
}

// The bounds of the parts do not fit Capacity, so a value of the parts could
// need more room than the text has.
template <std::size_t Capacity, TextPart... Parts>
    requires(!(detail::TextBoundSum{} + ... + detail::TextBoundSum{Parts::capacity}).fits(Capacity))
void join_text(Parts const&...) = delete("the bounds of the parts sum to more than the capacity of the text: give a "
                                         "larger capacity, or a part with a smaller bound");

// A part with no bound in its type, such as a TextView, could hold more than
// each capacity.
template <std::size_t Capacity, class... Parts>
    requires(!(TextPart<Parts> && ...))
void join_text(Parts const&...) = delete("a part of a join has a bound in its type: give a FixedText, a TextLiteral, "
                                         "a HexText or a DecimalText, and not a TextView");

}  // namespace foundation::core
