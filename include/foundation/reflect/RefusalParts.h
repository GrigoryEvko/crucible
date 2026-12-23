#pragma once

// A refusal at compile time whose text joins literals and names.
//
//   refuse_with_parts({"the type ", type, " has no number"}, type)
//
// Each part is a text with a zero after its last character, such as a literal
// or the name of a file that a source location gives, or it is a reflected
// entity, which gives its display string.  The door joins the parts to one
// text, and the compiler prints that text and the name of the culprit, as
// refuse_at_compile_time of foundation/reflect/Refusal.h does.
//
// A header that nearly each unit reads refuses through this door.  A
// ConstevalText of foundation/reflect/ConstevalText.h joins the same parts and
// more, such as a number, but its class costs each unit about 8 M instructions
// of the compiler more.  No function here is a template, so a call instantiates
// nothing.

#include <foundation/reflect/ConstevalList.h>
#include <foundation/reflect/Refusal.h>

#include <initializer_list>
#include <meta>

namespace foundation::reflect {

// One part of a text.  Each constructor is implicit, so a call names its parts
// in braces.
class RefusalPart final {
    char const* text_ = "";
    std::meta::info entity_{};

public:
    consteval RefusalPart(char const* characters) noexcept : text_{characters} {}
    consteval RefusalPart(std::meta::info named) noexcept : entity_{named} {}

    // Puts the characters of the part after the last character of a text.
    // Complexity: linear in the length of the part.
    consteval void append_to(ConstevalList<char>& joined) const {
        for (char const* letter = text_; *letter != '\0'; ++letter)
            joined.push(*letter);
        if (entity_ == std::meta::info{}) return;
        for (char const letter : std::meta::display_string_of(entity_))
            joined.push(letter);
    }
};

// Complexity: linear in the length of the joined text.
[[noreturn]] consteval void refuse_with_parts(std::initializer_list<RefusalPart> parts, std::meta::info culprit) {
    ConstevalList<char> joined;
    for (RefusalPart const& part : parts)
        part.append_to(joined);
    refuse_at_compile_time(detail::RefusalChars{joined.begin(), joined.size()}, culprit);
}

}  // namespace foundation::reflect
