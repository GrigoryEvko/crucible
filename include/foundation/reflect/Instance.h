#pragma once

// One reflection query answers "is T a specialization of this class
// template" for every wrapper, in place of a primary-plus-partial-
// specialization detector pair written once per wrapper.  It answers
// for a template with a non-type parameter as readily as for one with
// type parameters only, which the `template <class...> class` form
// cannot.
//
// The strip is what closes the slip-through: `Wrapper<int> const&`
// answers the same as `Wrapper<int>`.  The dealias is what lets an
// alias such as `Linear<int>` answer for the class template it names,
// and what keeps the strip itself, an alias specialization, from being
// mistaken for the type it strips.
//
// The query is a concept, and it has no value spelling.  A concept cannot
// be specialized, and the expression inside this one names only
// reflection functions: the strip is std::meta::remove_cvref, the
// function, and not the type trait, because a trait is a class template
// and a class template can be specialized.  So nothing a translation unit
// writes can change the answer for a type.  A variable template can be
// explicitly specialized, and a gate that read one would admit each class
// that a specialization marks, so no variable template spells the answer.

#include <foundation/reflect/Members.h>

#include <meta>

namespace foundation::reflect {

// True when T, stripped of cv and reference, is a specialization of the
// class template that Template reflects, written ^^Name.
template <class T, std::meta::info Template>
concept IsInstanceOf = std::meta::has_template_arguments(std::meta::dealias(std::meta::remove_cvref(^^T)))
                    && std::meta::template_of(std::meta::dealias(std::meta::remove_cvref(^^T))) == Template;

// True when T is a specialization of ANY of the templates named.  A
// recogniser for a family of wrappers is then the family written once,
// in the concept's own body, instead of one arm per member in a table
// that a port can carry with its arms removed.
template <class T, std::meta::info... Templates>
concept IsInstanceOfAny = (IsInstanceOf<T, Templates> || ...);

// The member with the name of the class that type reflects, or of one of
// its bases, that code outside the class can name, or a null reflection.
// A type that is not a class has no member.  The query reads the
// declarations of the class, so no specialization can add or hide a
// member.  A member of the class hides a member of a base with the same
// name.  The name is a string literal.  The function is not a template, so no
// translation unit can specialize the answer.  Complexity: linear in the
// members of the class and its bases.
[[nodiscard]] consteval std::meta::info member_named(std::meta::info type, char const* name) {
    const std::meta::info bare = std::meta::dealias(std::meta::remove_cvref(type));
    if (!std::meta::is_class_type(bare)) return {};
    const std::meta::access_context outside = std::meta::access_context::unprivileged();
    const std::meta::info own = member_named_in(bare, outside, name);
    if (own != std::meta::info{}) return own;
    for (const std::meta::info base : std::meta::bases_of(bare, outside)) {
        const std::meta::info inherited = member_named(std::meta::type_of(base), name);
        if (inherited != std::meta::info{}) return inherited;
    }
    return {};
}

}  // namespace foundation::reflect
