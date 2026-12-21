// The compile-time checks of foundation/reflect/Refusal.h.

#include <foundation/reflect/Refusal.h>

#include <meta>

namespace foundation::reflect::detail::refusal_checks {

// The texts that the door takes: a literal of plain characters or of UTF-8
// code units.  The callers of the base pass a string too.  No other code
// unit, no pointer and no other type is a text.
static_assert(RefusalText<char[5]> && RefusalText<char8_t[5]> && RefusalText<char const[5]>);
static_assert(!RefusalText<char32_t[5]> && !RefusalText<wchar_t[5]> && !RefusalText<char16_t[5]>);
static_assert(!RefusalText<char const*> && !RefusalText<char8_t const*>);
static_assert(!RefusalText<int> && !RefusalText<std::meta::info>);

// A check that refuses only on one path.  An evaluation that does not reach
// the door is a constant expression, so a check of a good reflection stays a
// constant, with a plain text and with a UTF-8 text.
consteval bool is_namespace_or_refused(std::meta::info entity) {
    if (!std::meta::is_namespace(entity)) refuse_at_compile_time("the check takes a namespace", entity);
    return true;
}
consteval bool is_type_or_refused(std::meta::info entity) {
    if (!std::meta::is_type(entity)) refuse_at_compile_time(u8"the check takes a type", entity);
    return true;
}
static_assert(is_namespace_or_refused(^^::foundation::reflect));
static_assert(is_type_or_refused(^^int));

}  // namespace foundation::reflect::detail::refusal_checks
