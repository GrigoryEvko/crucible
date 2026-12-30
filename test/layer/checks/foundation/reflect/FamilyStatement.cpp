// The compile-time checks of foundation/reflect/FamilyStatement.h.

#include <foundation/reflect/FamilyStatement.h>

#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>

namespace foundation::core::detail::family_statement_checks {

struct First;
struct Second;

struct[[= family_base{}]] Base {
    int kind = 0;
    using class_family = ClassFamily<&Base::kind, 0, family_member<1, First>, family_member<2, Second>>;
};
struct First : Base {
    int own = 0;
};
struct Second : Base {};

// The reader gives each class of a row, in the order of the rows, and not the base.
[[nodiscard]] consteval bool reads_both_members() {
    ::foundation::reflect::TypeNodeList const members = family_members_of_(^^Base);
    std::size_t count = 0;
    bool has_first = false;
    bool has_second = false;
    for (::foundation::reflect::TypeNode const& member : members) {
        has_first = has_first || (count == 0 && member.type == ^^First);
        has_second = has_second || (count == 1 && member.type == ^^Second);
        ++count;
    }
    return count == 2 && has_first && has_second;
}
static_assert(reads_both_members());

}  // namespace foundation::core::detail::family_statement_checks
