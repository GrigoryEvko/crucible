// SPDX-License-Identifier: Apache-2.0
//
// The refusal of a reflection at compile time, with no throw.
//
//   refuse_at_compile_time(text, culprit)   ends the constant evaluation, and
//                                           the compiler prints the text
//
// A consteval check of the base refuses a reflection that breaks its rule.
// The base builds with no exceptions, and GCC then refuses a throw, also in a
// constant evaluation.  So the door builds the std::meta::exception of the
// text and the culprit as a value, and it gives the text of that value to the
// builtin __builtin_constexpr_diag of GCC as an error, as libstdc++ <meta> does
// with no exceptions.  The compiler prints "error: constexpr message: TEXT".
// Then it prints the name of the refused entity as a note, "note: constexpr
// message: CULPRIT", so the door joins no texts.  Then the door ends the
// evaluation with __builtin_unreachable, as a throw ends it, so no check goes
// on with a refused value.  A call of a function that is not constexpr ends
// the evaluation too, but GCC then drops the message of the builtin in a unit
// with no exceptions.  A unit with exceptions, such as a vessel unit, gets the
// same message and the same end, so each header of the base has one form.
//
// The compiler can print the message more than one time, because it can
// evaluate one expression more than one time.  It prints the message also in
// an evaluation that it only tries, such as the operand of && after a false
// operand, where a throw stays silent.  So a refusal stops the build there
// too.  The door is consteval, so it emits no code.

#pragma once

#include <meta>

namespace foundation::reflect {

// A text of a refusal: a text that std::meta::exception of <meta> takes, of
// plain characters or of UTF-8 code units.  Such a text is a string literal,
// or a string or a view of the standard library.  A pointer is no text,
// because a constant evaluation cannot always read the characters behind it.
template <class Text>
concept RefusalText = !__is_pointer(Text) && __is_constructible(std::meta::exception, Text const&, std::meta::info);

// The class std::meta::exception, of <meta>, keeps the text of each such
// type as UTF-8 code units, and its u8what() is a view, which the builtin
// takes through `...`.  So the door names no type of the standard library
// other than those of <meta>, and it calls no member of a string.  The tag of
// the builtin takes only letters, digits and underscores, and a name holds
// other characters, such as the colons of a scope, so the name goes into a
// note of its own, and the tag stays empty.  The door is a template, so a
// header that includes it holds no call with no argument in a consteval
// function that is not a template (the rule header-checks).  Complexity: the
// length of the text and of the name of the culprit, at compile time.
template <RefusalText Text>
[[noreturn]] consteval void refuse_at_compile_time(Text const& text, std::meta::info culprit) {
    std::meta::exception const refusal{text, culprit};
    __builtin_constexpr_diag(2, "", refusal.u8what());
    if (culprit != std::meta::info{}) __builtin_constexpr_diag(0, "", std::meta::display_string_of(culprit));
    __builtin_unreachable();
}

namespace detail {

// The characters of a text that the constant evaluation built, for the builtin,
// which reads data() and size() of its message.
class RefusalChars final {
    char const* first_ = "";
    decltype(sizeof(0)) size_ = 0;

public:
    consteval RefusalChars(char const* first, decltype(sizeof(0)) size) noexcept : first_{first}, size_{size} {}

    [[nodiscard]] consteval char const* data() const noexcept { return first_; }
    [[nodiscard]] consteval decltype(sizeof(0)) size() const noexcept { return size_; }
};

}  // namespace detail

// The same refusal for a text that the constant evaluation built.  The builtin
// reads the characters inside the evaluation, so the text needs no static
// storage.
template <class Text>
    requires(__is_same(Text, detail::RefusalChars))
[[noreturn]] consteval void refuse_at_compile_time(Text const& text, std::meta::info culprit) {
    __builtin_constexpr_diag(2, "", text);
    if (culprit != std::meta::info{}) __builtin_constexpr_diag(0, "", std::meta::display_string_of(culprit));
    __builtin_unreachable();
}

}  // namespace foundation::reflect
