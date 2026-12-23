#pragma once

// The bridge between a TextView and a text that a constant evaluation builds.
//
//   append_text(text, part)  the characters of a TextView after the last
//                            character of a ConstevalText
//   mint_static_text(text)   the characters of a ConstevalText in static
//                            storage, as a TextView
//   BuildMessage{text}       a TextView as the message of a static_assert
//   build_message(text)      a ConstevalText as the message of a static_assert
//   message_on_refusal(is_admitted, ^^builder, {^^T})
//                            the text of a function template as the message of
//                            a static_assert, built only for a refusal
//
// Only a header that builds such a text includes this one.
// foundation/core/Text.h does not include it, because most units of a build
// read that header, and this one costs a unit about 23 M instructions of the
// compiler.

#include <foundation/core/Text.h>
#include <foundation/reflect/ConstevalText.h>

#include <concepts>
#include <cstddef>
#include <initializer_list>
#include <meta>

namespace foundation::core {

// The TextView of the characters of a text that a constant evaluation builds
// (foundation/reflect/ConstevalText.h).  freeze_text puts the characters into
// static storage, with a zero after the last one, so the view never dangles.
// The type of the text is a template parameter, so the call depends on the
// anchor of the text (foundation/reflect/Anchor.h).  Complexity: linear in
// the length, at compile time only.
template <std::same_as<::foundation::reflect::ConstevalText> Text>
[[nodiscard]] consteval TextView mint_static_text(Text const& text) noexcept {
    ::foundation::reflect::detail::NameChars const chars = ::foundation::reflect::freeze_text(text);
    return ::foundation::core::mint_static_text(chars.first, chars.size);
}

// Puts the characters of part after the last character of text.  Complexity:
// linear in the length of part, at compile time only.
consteval void append_text(::foundation::reflect::ConstevalText& text, TextView part) {
    for (char const letter : part)
        text.append(letter);
}

// A text as the message of a static_assert.  The compiler reads a message
// through data() and size(), and a TextView gives no address of its
// characters.  Both reads are consteval, so no code of the run time gets the
// address from this class.  An evaluation gives the message as its result
// only when the characters have static storage.
//
//   static_assert(offenders.size() == 0, BuildMessage{offenders});
class BuildMessage final {
    char const* first_ = "";
    std::size_t size_ = 0;

public:
    // The empty message.
    consteval BuildMessage() noexcept = default;

    consteval explicit BuildMessage(TextView text) noexcept : first_{detail::text_first_(text)}, size_{text.size()} {}

    [[nodiscard]] consteval char const* data() const noexcept { return first_; }
    [[nodiscard]] consteval std::size_t size() const noexcept { return size_; }
};

// The message of a static_assert from a text that a constant evaluation
// builds.  The compiler evaluates the message of an assertion that holds too.
// So a function that builds a text for a verdict gives an empty text for a
// verdict with no fault, and an empty text takes no static storage.
//
// Anchor is a parameter of the template that holds the assertion, for a text
// that does not depend on that template.  Then only a unit that instantiates
// the template pays for the static storage (foundation/reflect/Anchor.h).  A
// text of a verdict that depends on the template needs no anchor, and then all
// assertions of a unit share one build_message.  Complexity: linear in the
// length.
//
//   static_assert(verdict.is_admitted, build_message(refusal_text(verdict)));
template <class Anchor = void, std::same_as<::foundation::reflect::ConstevalText> Text>
[[nodiscard]] consteval BuildMessage build_message(Text const& text) {
    if (text.is_empty()) return {};
    return BuildMessage{::foundation::core::mint_static_text(text)};
}

// The message of a static_assert from the text of a function template.  Builder
// reflects the template of a consteval function with no parameter that gives a
// TextView, and arguments reflect its template arguments.  Only an assertion
// that fails makes the specialization.  So a class template with many
// instances declares no function for each of them, which costs the compiler
// more than the text does.
//
//   static_assert(is_admitted, message_on_refusal(is_admitted, ^^refusal_text, {^^Payload}));
[[nodiscard]] consteval BuildMessage message_on_refusal(bool is_admitted, std::meta::info builder,
                                                        std::initializer_list<std::meta::info> arguments) {
    if (is_admitted) return {};
    return BuildMessage{std::meta::extract<TextView (*)() noexcept>(std::meta::substitute(builder, arguments))()};
}

}  // namespace foundation::core
