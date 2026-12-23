// The compile-time checks of foundation/reflect/ConstevalText.h.

#include <foundation/reflect/ConstevalText.h>

#include <foundation/core/Text.h>
#include <foundation/reflect/Anchor.h>

#include <type_traits>

namespace foundation::reflect {

namespace detail::consteval_text_self_test {

struct Named {};
template <class T>
struct Holder;

// True when the text ends with the characters of wanted.
consteval bool ends_with(ConstevalText const& text, ::foundation::core::TextView wanted) {
    if (text.size() < wanted.size()) return false;
    std::size_t index = text.size() - wanted.size();
    for (char const letter : wanted) {
        if (text.begin()[index] != letter) return false;
        ++index;
    }
    return true;
}

consteval bool holds(ConstevalText const& text, ::foundation::core::TextView wanted) {
    return text.size() == wanted.size() && ends_with(text, wanted);
}

static_assert(ConstevalText{}.is_empty() && ConstevalText{}.size() == 0);
static_assert(holds(ConstevalText{"a literal"}, "a literal"));
static_assert(holds(ConstevalText{""}, ""));

// Each append puts its characters after the last one.
consteval bool appends_each_form() {
    ConstevalText text{"a"};
    text.append('b');
    text.append("cd");
    text.append("");
    text.append(NameChars{"xyz", 2});
    text.append_until_zero("");
    text.append_until_zero("ef\0gh");
    text.append_identifier(^^Named);
    ConstevalText const other{"!"};
    text.append(other);
    text.append(other);
    return holds(text, "abcdxyefNamed!!") && holds(other, "!");
}
static_assert(appends_each_form());

// A display string has a scope that depends on the unit, so the check reads its
// last characters.
consteval ConstevalText display(std::meta::info entity) {
    ConstevalText text;
    text.append_display_string(entity);
    return text;
}
static_assert(ends_with(display(^^Holder<int>), "Holder<int>") && !ends_with(display(^^Holder<int>), "Holder<long>"));
static_assert(holds(display(^^int*), "int*"));

// A number gives its decimal digits: zero, one digit, a zero inside, and the
// largest number of 64 bits, which has 20 digits.
consteval bool appends_numbers() {
    ConstevalText text;
    text.append_decimal(0);
    text.append(' ');
    text.append_decimal(7);
    text.append(' ');
    text.append_decimal(1050);
    text.append(' ');
    text.append_decimal(~std::uint64_t{0});
    return holds(text, "0 7 1050 18446744073709551615");
}
static_assert(appends_numbers());

// The frozen characters have static storage, a zero after the last one, and
// the count of the text.
inline constexpr NameChars kFrozen = freeze_text(ConstevalText{"static"});
static_assert(kFrozen.size == 6 && kFrozen.first[0] == 's' && kFrozen.first[5] == 'c' && kFrozen.first[6] == '\0');
static_assert(freeze_text(ConstevalText{}).size == 0 && freeze_text(ConstevalText{}).first[0] == '\0');

// Two texts with the same characters give the same storage.
static_assert(freeze_text(ConstevalText{"static"}).first == kFrozen.first);

// The type of an anchored text depends on the parameter of its template.
template <class Param>
consteval NameChars name_of() {
    anchored_t<^^Param, ConstevalText> text{"name of "};
    text.append_identifier(^^Param);
    return freeze_text(text);
}
static_assert(name_of<Named>().size == 13 && name_of<Named>().first[8] == 'N');

// A text does not copy, as its list does not.
static_assert(!std::is_copy_constructible_v<ConstevalText> && !std::is_copy_assignable_v<ConstevalText>);

}  // namespace detail::consteval_text_self_test

}  // namespace foundation::reflect
