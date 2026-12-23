// The compile-time checks of foundation/reflect/RefusalParts.h.

#include <foundation/reflect/RefusalParts.h>

#include <foundation/core/Text.h>

#include <initializer_list>
#include <meta>

namespace foundation::reflect::detail::refusal_parts_checks {

// True when the parts, one after the other, give the characters of wanted.
consteval bool joins_to(std::initializer_list<RefusalPart> parts, ::foundation::core::TextView wanted) {
    ConstevalList<char> joined;
    for (RefusalPart const& part : parts)
        part.append_to(joined);
    if (joined.size() != wanted.size()) return false;
    std::size_t index = 0;
    for (char const letter : wanted) {
        if (joined[index] != letter) return false;
        ++index;
    }
    return true;
}

// A literal gives its characters before the zero, and an entity gives its
// display string.  The parts stand in the order of the call.
static_assert(joins_to({}, "") && joins_to({""}, ""));
static_assert(joins_to({"abc"}, "abc") && joins_to({^^int}, "int"));
static_assert(joins_to({"the type ", ^^int, "", " beside ", ^^char, "."}, "the type int beside char."));
static_assert(!joins_to({^^int, "the type "}, "the type int"));

// An evaluation that does not reach the door is a constant expression.
consteval bool is_type_or_refused(std::meta::info entity) {
    if (!std::meta::is_type(entity)) refuse_with_parts({"the check takes a type, and ", entity, " is none"}, entity);
    return true;
}
static_assert(is_type_or_refused(^^int));

}  // namespace foundation::reflect::detail::refusal_parts_checks
