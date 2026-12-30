#pragma once

// The order in which the members of a class end.
//
//   check_end_order<Class>()   true, or a refusal that names two members
//   ends_in_order<Class>()     the same question as a bool, for a test
//
// A class ends its members in the reverse order of their declarations.  The end
// of a member can run code, as the end of a thread member joins its thread.
// That code can use each object that the member borrows.  So a member that
// borrows a different member of its class stands after that member, and ends
// first.
//
// The check reads the class with reflection, and no code states a list.  It
// looks for each class with a destructor of its own in a member, at each depth,
// and it takes two facts of what such a class reaches:
//   - The classes that it borrows: the target of each borrow class of the base
//     (foundation/BorrowStatement.h), and the class behind each pointer and each
//     reference.  Each member that holds such a class stands before the borrower.
//   - An erased call, such as a CallRef or an ErasedCall (calls_erased of
//     foundation/core/TypeParts.h).  Its callable can use the whole object, so
//     such a member stands last.
// An owner that states by_arguments{}, such as a Box, holds the classes of the
// arguments that it owns.  Its own destructor ends them and reads nothing of them,
// so each argument gives its own facts.  A member that holds a class of the target
// itself can borrow its own part, so it asks for no order with that class.  But its
// destructor can use that part, so each class that the part borrows counts too.  So
// the thread of an owner uses each object that its owner borrows.
//
// A member with no such destructor reads nothing at its end, so it can hold a
// borrow of a later member.  The check matches by the type.  So it refuses a
// class with two members of one type when a third member borrows the first one
// and the second one stands after it (fail closed).  A base ends after each
// member, and the check reads no borrow of a base (fail open).
//
// One evaluation walks each class that the members reach, so a class of the
// product has its check in the check file of its header, and not in the header.
// Complexity: the classes that the members reach, times the length of the lists.

#include <foundation/BorrowStatement.h>
#include <foundation/Platform.h>
#include <foundation/core/TypeParts.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>

namespace foundation::core {

namespace detail::end_order {

// What the object of one member reaches: the classes that it holds or owns, and
// what a destructor in it can use: the classes that it holds there, the classes
// that it borrows there, and an erased call.
struct EndReach {
    ::foundation::reflect::TypeNodeList held{};
    ::foundation::reflect::TypeNodeList used{};
    ::foundation::reflect::TypeNodeList lent{};
    bool uses_erased_call = false;
};

// True when a node of the list names the type.  Complexity: linear in the list.
[[nodiscard]] consteval bool names_type(::foundation::reflect::TypeNodeList const& list, std::meta::info type) {
    for (::foundation::reflect::TypeNode const& node : list) {
        if (node.type == type) return true;
    }
    return false;
}

// Adds the type to the list, and returns false when the list names it already.
consteval bool add_type(::foundation::reflect::TypeNodeList& list, std::meta::info type) {
    if (names_type(list, type)) return false;
    list.push_back(::foundation::reflect::TypeNode{type});
    return true;
}

// Adds the class behind a pointer, a reference or a borrow class to the list.
consteval void add_lent(EndReach& reach, std::meta::info target) {
    std::meta::info const type = ::foundation::reflect::bare_type(std::meta::remove_all_extents(target));
    if (is_class_or_union_(type)) add_type(reach.lent, type);
}

// True when the complete class has a destructor with a body of its own.  A class whose
// destructor is not public counts too (fail closed).  Complexity: linear in the members
// of the class.
[[nodiscard]] consteval bool has_own_destructor(std::meta::info type) {
    if (std::meta::is_trivially_destructible_type(type)) return false;
    std::meta::info const open =
        ::foundation::reflect::find_member(type, std::meta::access_context::unprivileged(),
                                           [](std::meta::info member) { return std::meta::is_destructor(member); });
    return open == std::meta::info{} || (std::meta::is_user_provided(open) && !std::meta::is_defaulted(open));
}

// Adds what an object of the declared type reaches.  IS_USED tells that a
// destructor around the object can use it.  Complexity: linear in the classes
// that the object holds, times the length of the lists.
consteval void read_reach(EndReach& reach, std::meta::info declared, bool is_used) {
    std::meta::info const object = std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(declared)));
    if (std::meta::is_reference_type(object) || std::meta::is_pointer_type(object)) {
        if (is_used) add_lent(reach, std::meta::remove_pointer(std::meta::remove_reference(object)));
        return;
    }
    if (!is_class_or_union_(object)) return;
    if (!std::meta::is_complete_type(object)) {
        add_type(reach.held, object);
        return;
    }
    bool const is_used_around = is_used;
    is_used = is_used || has_own_destructor(object);
    bool const is_new = add_type(reach.held, object);
    if (is_used ? !add_type(reach.used, object) : !is_new) return;
    if (::foundation::reflect::carries_annotation(object, ^^calls_erased)) {
        reach.uses_erased_call = reach.uses_erased_call || is_used;
        return;
    }
    ::foundation::transfer::detail::BorrowTarget const target =
        ::foundation::transfer::detail::borrow_target_of(object);
    if (target.is_found) {
        if (is_used) add_lent(reach, target.node.type);
        return;
    }
    for (::foundation::reflect::TypeNode const& part :
         ::foundation::reflect::member_components_of(::foundation::reflect::TypeNode{object, true})) {
        if (!part.was_reference) {
            read_reach(reach, part.type, is_used);
        } else if (is_used) {
            add_lent(reach, part.type);
        }
    }
    ::foundation::transfer::detail::OwnedArguments const owned =
        ::foundation::transfer::detail::owned_arguments_of(object);
    if (!owned.is_stated()) return;
    std::size_t position = 0;
    for (::foundation::reflect::TypeNode const& argument :
         ::foundation::reflect::argument_components_of(::foundation::reflect::TypeNode{object, true})) {
        if (owned.owns(position) && !argument.is_value_argument) read_reach(reach, argument.type, is_used_around);
        ++position;
    }
}

// What the object of a member reaches.  A destructor that borrows a class around it,
// as the thread of an owner borrows the owner, can use each part of that object, so the
// walk reads the parts again as used.  Complexity: as read_reach, two times.
consteval void read_member(EndReach& reach, std::meta::info declared) {
    read_reach(reach, declared, false);
    for (std::size_t index = 0; index < reach.lent.size(); ++index) {
        std::meta::info const target = reach.lent.begin()[index].type;
        if (names_type(reach.held, target)) read_reach(reach, target, true);
    }
}

// Two members in the wrong order, or two null reflections.
struct EarlyEnd {
    std::meta::info borrower{};
    std::meta::info lender{};
};

// The last member whose end can use a later member of the class, with that later
// member (the two facts of the check).
//
// The walk goes from the last member to the first one, and it keeps what the
// members after the borrower hold, so it reads each member one time.
[[nodiscard]] consteval EarlyEnd find_early_end(std::meta::info type) {
    ::foundation::reflect::TypeNodeList const parts =
        ::foundation::reflect::member_components_of(::foundation::reflect::TypeNode{type, true});
    ::foundation::reflect::TypeNodeList later;
    std::meta::info next{};
    for (std::size_t index = parts.size(); index > 0; --index) {
        ::foundation::reflect::TypeNode const& part = parts.begin()[index - 1];
        if (part.member == std::meta::info{}) break;
        EndReach reach;
        if (!part.was_reference) read_member(reach, std::meta::type_of(part.member));
        if (reach.uses_erased_call && next != std::meta::info{}) return EarlyEnd{part.member, next};
        for (::foundation::reflect::TypeNode const& target : reach.lent) {
            if (names_type(reach.held, target.type)) continue;
            for (::foundation::reflect::TypeNode const& held : later) {
                if (held.type == target.type) return EarlyEnd{part.member, held.member};
            }
        }
        for (::foundation::reflect::TypeNode const& held : reach.held) {
            ::foundation::reflect::TypeNode kept = held;
            kept.member = part.member;
            later.push_back(kept);
        }
        next = part.member;
    }
    return EarlyEnd{};
}

// Stops the build with the names of the two members.
template <std::meta::info Borrower, std::meta::info Lender>
consteval bool refuse_early_end() {
    static_assert(Borrower == std::meta::info{},
                  "end order: the end of a member runs code and can use a later member of the class, which ended "
                  "before it.  A class ends its members in the reverse order of their declarations, so declare the "
                  "later member first.  The next two messages name the member that must stand later, and then the "
                  "member that it can use");
    static_assert(Borrower == std::meta::info{}, std::meta::display_string_of(Borrower));
    static_assert(Borrower == std::meta::info{}, std::meta::display_string_of(Lender));
    return false;
}

}  // namespace detail::end_order

// True when each member of the complete class Class ends before each member that
// its end can use (the order).
template <class Class>
[[nodiscard]] consteval bool ends_in_order() {
    constexpr detail::end_order::EarlyEnd early = detail::end_order::find_early_end(^^Class);
    return early.borrower == std::meta::info{};
}

// The same answer, and a class in the wrong order stops the build with the names
// of the two members.
template <class Class>
[[nodiscard]] consteval bool check_end_order() {
    constexpr detail::end_order::EarlyEnd early = detail::end_order::find_early_end(^^Class);
    if constexpr (early.borrower == std::meta::info{}) {
        return true;
    } else {
        return detail::end_order::refuse_early_end<early.borrower, early.lender>();
    }
}

}  // namespace foundation::core
