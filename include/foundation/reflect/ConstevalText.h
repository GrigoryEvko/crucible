#pragma once

// A text that a constant evaluation builds, and its characters in static
// storage.
//
//   ConstevalText text{"the prefix "}
//   text.append(letter)             one character
//   text.append("a literal")        the characters before the zero of a literal
//   text.append(other)              the characters of another ConstevalText
//   text.append(chars)              the characters of a NameChars
//   text.append_until_zero(chars)   the characters before the zero of a
//                                   constant text
//   text.append_identifier(entity)  the identifier of a reflected entity
//   text.append_display_string(entity)
//                                   the display string of a reflected entity
//   text.append_decimal(value)      the decimal digits of an unsigned number
//   text.size(), text.is_empty(), a loop over the characters
//   freeze_text(text)               the characters in static storage, with a
//                                   zero after the last one, as a NameChars
//   refuse_at_compile_time(text, culprit)
//                                   ends the evaluation, and the compiler
//                                   prints the text
//
// The text of a refusal, of a diagnostic and of a name comes from the names of
// the program, so no literal can hold it.  The text lives in the evaluation
// alone, on a ConstevalList of its characters, and only freeze_text puts
// characters into the program.  foundation/core/BuildText.h appends a TextView
// and gives the frozen characters as a TextView, because this header is on a
// lower layer.
//
// Anchor of a text
//   GCC evaluates a call where its template stands when no argument depends on
//   a template parameter, and the first freeze_text of a unit costs about 19 M
//   instructions (foundation/reflect/Anchor.h).  So a function template gives
//   its text the type anchored_t<^^Param, ConstevalText>.  freeze_text takes the
//   type of its text as a template parameter, so its call then depends on Param
//   too.
//
// Each append walks its characters one time.  It takes a literal as an array
// and a name as a pointer with a count, so no step compares a pointer with
// null.  GCC refuses that compare for the address of a static string under
// -fno-delete-null-pointer-checks.

#include <foundation/reflect/ConstevalList.h>
#include <foundation/reflect/EnumName.h>
#include <foundation/reflect/Refusal.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>

namespace foundation::reflect {

class ConstevalText final {
public:
    consteval ConstevalText() noexcept = default;

    // The characters of a literal.
    template <std::size_t Size>
    consteval explicit ConstevalText(char const (&literal)[Size]) {
        append(literal);
    }

    [[nodiscard]] consteval std::size_t size() const noexcept { return letters_.size(); }
    [[nodiscard]] consteval bool is_empty() const noexcept { return letters_.is_empty(); }
    [[nodiscard]] consteval char const* begin() const noexcept { return letters_.begin(); }
    [[nodiscard]] consteval char const* end() const noexcept { return letters_.end(); }

    consteval void append(char letter) { letters_.push(letter); }

    // Complexity of each append below: linear in the characters that it adds.
    template <std::size_t Size>
    consteval void append(char const (&literal)[Size]) {
        append_run_(literal, Size - 1);
    }
    consteval void append(ConstevalText const& other) { letters_.append(other.letters_); }
    consteval void append(detail::NameChars chars) { append_run_(chars.first, chars.size); }

    consteval void append_identifier(std::meta::info entity) { append(detail::read_identifier_chars(entity)); }

    // The characters before the first zero of a constant text, such as the name
    // of a file that a source location gives.
    consteval void append_until_zero(char const* text) {
        for (; *text != '\0'; ++text)
            letters_.push(*text);
    }

    // A zero follows the last character of a display string, and none stands
    // before it.
    consteval void append_display_string(std::meta::info entity) {
        append_until_zero(std::meta::display_string_of(entity).data());
    }

    consteval void append_decimal(std::uint64_t value) {
        // The digits come from the last one back.  A number of 64 bits has at
        // most 20 of them.
        char digits[20]{};
        std::size_t count = 0;
        do {
            digits[count] = "0123456789"[value % 10];
            value /= 10;
            ++count;
        } while (value != 0);
        for (; count != 0; --count)
            letters_.push(digits[count - 1]);
    }

private:
    consteval void append_run_(char const* first, std::size_t count) {
        for (std::size_t index = 0; index < count; ++index)
            letters_.push(first[index]);
    }

    ConstevalList<char> letters_{};
};

// The characters of the text in static storage.  Two texts with the same
// characters give the same storage.  Complexity: linear in the length.
template <std::same_as<ConstevalText> Text>
[[nodiscard]] consteval detail::NameChars freeze_text(Text const& text) {
    return detail::NameChars{std::define_static_string(text), text.size()};
}

// Ends the constant evaluation, and the compiler prints the text and the name
// of the culprit (foundation/reflect/Refusal.h).
template <std::same_as<ConstevalText> Text>
[[noreturn]] consteval void refuse_at_compile_time(Text const& text, std::meta::info culprit) {
    refuse_at_compile_time(detail::RefusalChars{text.begin(), text.size()}, culprit);
}

}  // namespace foundation::reflect
