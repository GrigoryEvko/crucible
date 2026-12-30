#pragma once

// The statement of a class family with a tag (foundation/core/ClassFamily.h), and
// the one reader of its member classes.
//
//   family_base{}               the mark of the base class of a family
//   ClassFamily<&Base::tag, own, rows...>
//                               the statement, as the member alias class_family
//                               of the base
//   family_member<tag, Member>  one row of the statement
//   family_members_of_(type)    the member classes of a base with the mark
//
// A reference, a pointer or a borrow of the base can name an object of each member
// class.  So each walk of a gate that reaches the base also reads each member class:
// the walks of foundation/Transfer.h, and the kept parts of a class of
// foundation/core/TypeParts.h.  A base subobject of a member class is no such place:
// its object is one of that member class, and the walk knows it.
//
// The header is below foundation/Transfer.h, so each of these walks reads the
// statement with one reader.

#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>

#include <meta>

namespace foundation::core {

// The base class of the family states the mark family_base{}, and in its own
// body the member alias class_family, a ClassFamily: the pointer to its tag
// member, the tag of an object of the base class itself, and one
// family_member for each class that derives from it, with the tag of an object
// of that class.  The door of foundation/core/ClassFamily.h checks the rest of
// the statement.
struct family_base final {};

template <auto TagMember, auto OwnTag, class... Rows>
struct ClassFamily final {};

template <auto Tag, class Member>
struct family_member final {};

namespace detail {

// The refusal of a class that states family_base{} with no statement that the
// read takes.  Only the read of such a class instantiates it.  The condition
// depends on Class and is false for each class.
template <class Class>
consteval bool refuse_unread_family_statement_() {
    static_assert(sizeof(Class) == 0,
                  "this class states family_base{}, and its own member alias class_family is no ClassFamily whose "
                  "rows each name a class that derives from it: state using class_family = ClassFamily<&Class::tag, "
                  "the own tag, family_member<tag, Derived>...> in the body of the class "
                  "(foundation/core/ClassFamily.h)");
    return false;
}

template <class Class>
inline constexpr bool refuses_unread_family_statement_v = refuse_unread_family_statement_<Class>();

// The refusal of a read of a family base before each member class of its
// family is complete.  A walk would miss the parts of that class in the whole
// unit.  The condition depends on Class and is false for each class.
template <class Class>
consteval bool refuse_family_read_before_its_members_() {
    static_assert(sizeof(Class) == 0,
                  "a walk reads this family base before the definition of each member class of its family, so its "
                  "kept parts would miss a member class: define each class of the family before a gate reads the "
                  "base (foundation/core/ClassFamily.h)");
    return false;
}

template <class Class>
inline constexpr bool refuses_family_read_before_its_members_v = refuse_family_read_before_its_members_<Class>();

// Stops the build with the refusal of the variable template for the class.
consteval void stop_at_family_base_(std::meta::info refusal, std::meta::info type) {
    std::meta::info const arguments[] = {type};
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(refusal, arguments)));
}

// The member classes of the family that the class states, in the order of the
// rows.  The class states family_base{}.  The read takes the public alias that
// the class itself declares, so an alias that a derived class inherits states no
// family of it.  The doors of foundation/core/ClassFamily.h read the same alias
// from outside the class, so it is public there too.  A statement that the read
// cannot take, and a member class that is not complete at the read, stop the
// build.  Complexity: linear in the members of the class and in the rows of its
// statement.
[[nodiscard]] consteval ::foundation::reflect::TypeNodeList family_members_of_(std::meta::info type) {
    ::foundation::reflect::TypeNodeList members;
    std::meta::info const alias =
        ::foundation::reflect::member_named_in(type, std::meta::access_context::unprivileged(), "class_family");
    bool const has_alias = alias != std::meta::info{} && std::meta::is_type_alias(alias);
    std::meta::info const statement = has_alias ? std::meta::dealias(alias) : std::meta::info{};
    if (!has_alias || !std::meta::has_template_arguments(statement)
        || std::meta::template_of(statement) != ^^ClassFamily) {
        stop_at_family_base_(^^refuses_unread_family_statement_v, type);
        return members;
    }
    // The pointer to the tag member and each tag are values, and only a row and the
    // class of a row are types.
    for (::foundation::reflect::TypeNode const& row :
         ::foundation::reflect::argument_components_of(::foundation::reflect::TypeNode{statement, true})) {
        if (row.is_value_argument) continue;
        if (!std::meta::has_template_arguments(row.type) || std::meta::template_of(row.type) != ^^family_member) {
            stop_at_family_base_(^^refuses_unread_family_statement_v, type);
            return members;
        }
        std::meta::info member{};
        for (::foundation::reflect::TypeNode const& argument : ::foundation::reflect::argument_components_of(row)) {
            if (!argument.is_value_argument) member = argument.type;
        }
        if (!std::meta::is_class_type(member) || !std::meta::is_complete_type(member)) {
            stop_at_family_base_(^^refuses_family_read_before_its_members_v, type);
            return members;
        }
        if (member == type || !std::meta::is_base_of_type(type, member)) {
            stop_at_family_base_(^^refuses_unread_family_statement_v, type);
            return members;
        }
        members.push_back(::foundation::reflect::TypeNode{member, true});
    }
    return members;
}

}  // namespace detail

}  // namespace foundation::core
