#pragma once

// The bridge between a TextView and a text that a constant evaluation builds.
//
//   append_text(text, part)  the characters of a TextView after the last
//                            character of a ConstevalText
//   mint_static_text(text)   the characters of a ConstevalText in static
//                            storage, as a TextView
//   BuildMessage{text}       a TextView as the message of a static_assert
//
// Only a header that builds such a text includes this one.
// foundation/core/Text.h does not include it, because most units of a build
// read that header, and this one costs a unit about 23 M instructions of the
// compiler.

#include <foundation/core/Text.h>
#include <foundation/reflect/ConstevalText.h>

#include <concepts>
#include <cstddef>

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

}  // namespace foundation::core
