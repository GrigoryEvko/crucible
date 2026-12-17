#pragma once

// The order of two members of one class: a lender before its borrowers.
//
//   lends_before<^^Class::lender_, ^^Class::borrower_>()
//
// A class builds its members in the order of their declarations, and it ends
// them in the reverse order.  So a member that borrows another member of its
// class, such as a seat that holds a Ref of the pool of its host, ends before
// its lender only when the lender is declared first.  lends_before reads the
// two members with reflection.  It gives true when both are non-static data
// members of one class and the lender comes first.  A class states the order
// with a static_assert in a complete-class context of its own, such as the
// body of a constructor, so a move of a member breaks the build.
//
// The check reads the order of the declarations, not the offsets, so a member
// with [[no_unique_address]], which can share an offset with another, keeps
// its place.  It reads the members with the access of its call site, which
// the default argument gives, so it walks the private members only inside
// their class.  A member that the call site cannot reach drops out of both
// positions, so the order of the two members stays.  Complexity: linear in
// the members of the class, at compile time.

#include <foundation/Platform.h>
#include <foundation/reflect/Members.h>

#include <cstddef>
#include <meta>

namespace foundation {

namespace detail::member_order {

// The position of a non-static data member among the non-static data members
// of its class that the access reaches, in the order of the declarations.
// The walk of the scope is find_member of foundation/reflect/Members.h.
[[nodiscard]] consteval std::size_t position_of(std::meta::info member, std::meta::access_context access) {
    std::size_t position = 0;
    static_cast<void>(::foundation::reflect::find_member(std::meta::parent_of(member), access,
                                                         [member, &position](std::meta::info declared) consteval {
                                                             if (!std::meta::is_nonstatic_data_member(declared))
                                                                 return false;
                                                             if (declared == member) return true;
                                                             ++position;
                                                             return false;
                                                         }));
    return position;
}

}  // namespace detail::member_order

// True when Lender and Borrower are non-static data members of one class and
// Lender is declared before Borrower, so Borrower ends first (the order).
// The caller gives no argument: the default is the access of its call site.
template <std::meta::info Lender, std::meta::info Borrower>
[[nodiscard]] consteval bool lends_before(std::meta::access_context access = std::meta::access_context::current()) {
    if (!std::meta::is_nonstatic_data_member(Lender) || !std::meta::is_nonstatic_data_member(Borrower)) return false;
    if (std::meta::parent_of(Lender) != std::meta::parent_of(Borrower)) return false;
    return detail::member_order::position_of(Lender, access) < detail::member_order::position_of(Borrower, access);
}

}  // namespace foundation
