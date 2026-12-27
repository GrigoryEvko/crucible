#pragma once

// The result gate of each scope mint: the gate and the return type that keep
// the scope brand out of the result of the mint.
//
//   scope_result_t<Fresh, Result>
//                       the return type of a scope mint: Result, which holds
//                       no value of the scope brand Fresh
//   LeavesScope<Given, Brand>
//                       void, or a type whose value holds no value of the brand
//
// Scope brand
//     A scope mint gives its brand to a body and to no result (foundation/
//     Brand.h).  One call site of the mint gives each of its calls one brand,
//     so a value of the brand that leaves one call would stand in for a value
//     of the next call, such as an index of a long view in a short view.
//
// Head
//     A scope mint takes CRUCIBLE_SCOPE_BRAND of foundation/Brand.h as the
//     default of its last template parameter, and gives its result through
//     scope_result_t of that brand:
//
//         template <class... Refused, class Body,
//                   ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
//             requires NamesNoArgument<Refused...> && ScopeBody<Body, Fresh>
//         [[nodiscard]] constexpr scope_result_t<Fresh, Given<Body, Fresh>>
//         mint_scope(Body&& body) noexcept;
//
//     A mint whose brand shows the calls that enclose its call takes
//     CRUCIBLE_CALL_LIFE of that header in place of the last parameter.  Its brand is
//     then the life of the call, which names the scope brand and the body
//     (foundation/core/Life.h).
//
//     A function template cannot state a fact about its own return type in a
//     constraint, and no census of a unit reads a function template.  So the
//     class of the return type holds the gate, and each instance of the mint
//     runs it.  The compiler checks the constraints of a mint before it reads
//     the return type, so the gates of a door run first, and a body that a
//     gate refuses gets no call to compute its result.  A door that admits a
//     result with the brand stops the build at the return type, with the text
//     of the class ScopeResult.  So each door states LeavesScope in its own
//     gate too, and a deleted twin of the door gives the reason of the
//     refusal.  scope_result_t<Fresh, auto> does not compile, so each mint
//     spells its result type.  A deleted twin returns void, which gives no
//     value of the brand.  The rule brand-escape refuses a function with a
//     scope brand in a default template argument whose result does not go
//     through scope_result_t of that brand.
//
// Gate
//     LeavesScope walks the type of the result.  Only the body of a scope mint
//     can name its brand, so a class outside the body holds a value of the
//     brand only when its name shows the brand.  The walk reads, at each depth:
//       - the template arguments of a class or of a union, and those of each
//         class that encloses it.  So a row of a table of the brand does not
//         leave the scope.  A member template that stands as an argument gives
//         the class that it is a member of
//       - the captures of a closure, and the bases and the members of a complete
//         local class
//       - the bases and the members of a class with an argument that can hide a
//         type (hidden types)
//     A class of a namespace with none of these cannot name the brand, so the
//     walk reads no member of it.  An enumerator holds a number, so an
//     enumeration leaves each scope.  A value that a type erases, such as a
//     function object that captures an index, holds no brand in its type, and
//     the erase doors refuse a scope brand (HoldsNoScopeBrand of
//     foundation/core/CallRef.h, and rule 4 of foundation/Closure.h for the body
//     of a thread that no frame joins).
//
// Hidden types
//     A class template can take the type of a member from an argument that does
//     not show the type.  A class of a body names a loan as a member type, a
//     signature names it as its result, and a reflection gives it as a value.
//     The walk then finds the loan only in the member.  These arguments hide no
//     type, and the list is closed, so each other argument hides one:
//       - a number, void or nullptr_t, as a type, and a number as a value
//       - a class, a union or an enumeration outside each function and outside
//         each specialization, and an enumerator of such an enumeration.  Its
//         definition stands outside the body, so it cannot name the brand
//       - a specialization, or a class inside one, whose own arguments hide no
//         type.  The walk lists those arguments
//       - a template of a namespace, or of a class that hides no type
//     A pointer, a reference and an array count as their target.  So these
//     arguments hide a type: a closure, a class or an enumeration that a function
//     defines, a function type, a member pointer, an enumeration inside a
//     specialization, a reflection, a value of a class and an address.  An argument
//     that hides a type makes the walk read more, and it refuses no class by itself.

#include <foundation/Brand.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/reflect/ConstevalList.h>
#include <foundation/reflect/TypeComponents.h>

#include <meta>
#include <type_traits>

namespace foundation::core {

namespace detail {

// The type with no reference, no cv-qualifier, no pointer and no array
// extent.  Complexity: linear in the pointers and extents of the type.
[[nodiscard]] consteval std::meta::info scope_brand_core_(std::meta::info type) {
    std::meta::info bare = std::meta::dealias(std::meta::remove_cvref(type));
    while (std::meta::is_pointer_type(bare) || std::meta::is_array_type(bare)) {
        std::meta::info const inner =
            std::meta::is_pointer_type(bare) ? std::meta::remove_pointer(bare) : std::meta::remove_all_extents(bare);
        bare = std::meta::dealias(std::meta::remove_cv(inner));
    }
    return bare;
}

// True when a function defines the class, directly or through the classes
// that enclose it (scope brand).  Complexity: linear in the classes that
// enclose the class.
[[nodiscard]] consteval bool is_local_class_(std::meta::info type) {
    std::meta::info scope = std::meta::parent_of(type);
    while (!std::meta::is_namespace(scope)) {
        if (std::meta::is_function(scope)) return true;
        scope = std::meta::parent_of(scope);
    }
    return false;
}

// True when the name of the class shows no type: a class that is no
// specialization, in a namespace or in classes that are none either.
// Complexity: linear in the classes that enclose the class.
[[nodiscard]] consteval bool shows_no_type_(std::meta::info type) {
    std::meta::info scope = type;
    while (std::meta::is_type(scope)) {
        if (std::meta::has_template_arguments(scope)) return false;
        scope = std::meta::parent_of(scope);
    }
    return std::meta::is_namespace(scope);
}

[[nodiscard]] consteval bool can_hide_type_(std::meta::info type);

// True when the template argument can hide a type (hidden types).
[[nodiscard]] consteval bool can_argument_hide_type_(std::meta::info argument) {
    if (std::meta::is_type(argument)) return can_hide_type_(argument);
    if (std::meta::is_template(argument)) {
        std::meta::info const owner = std::meta::parent_of(argument);
        return std::meta::is_type(owner) && can_hide_type_(owner);
    }
    std::meta::info const held = std::meta::dealias(std::meta::remove_cvref(std::meta::type_of(argument)));
    return !std::meta::is_arithmetic_type(held) && !(std::meta::is_enum_type(held) && shows_no_type_(held));
}

// True when a class template can take from the type a second type that the walk
// does not list (hidden types).  The answer is false only for the closed list
// of the types that hide none.  Complexity: linear in the length of the name of
// the type.
[[nodiscard]] consteval bool can_hide_type_(std::meta::info type) {
    std::meta::info const core = scope_brand_core_(type);
    if (std::meta::is_enum_type(core)) return !shows_no_type_(core);
    if (!is_class_or_union_(core)) {
        return !std::meta::is_arithmetic_type(core) && !std::meta::is_void_type(core)
            && !std::meta::is_null_pointer_type(core);
    }
    if (shows_no_type_(core)) return false;
    if (is_local_class_(core)) return true;
    for (std::meta::info scope = core; std::meta::is_type(scope); scope = std::meta::parent_of(scope)) {
        if (!std::meta::has_template_arguments(scope)) continue;
        for (std::meta::info const argument : ::foundation::reflect::read_template_arguments(scope)) {
            if (can_argument_hide_type_(argument)) return true;
        }
    }
    return false;
}

// Lists the core of each type that the name of the class shows (gate): the type
// arguments, the types of the value arguments, the type that a reflection names,
// and the class of a member template, each of the class and of each class that
// encloses it.  True when an argument can hide a type (hidden types).
// Complexity: linear in the length of the name of the class.
[[nodiscard]] consteval bool list_shown_cores_(TypeWalk& walk, std::meta::info type, WalkRegion region) {
    bool can_hide_type = false;
    for (std::meta::info scope = type; std::meta::is_type(scope); scope = std::meta::parent_of(scope)) {
        if (!std::meta::has_template_arguments(scope)) continue;
        for (std::meta::info const argument : ::foundation::reflect::read_template_arguments(scope)) {
            can_hide_type = can_hide_type || can_argument_hide_type_(argument);
            std::meta::info shown = argument;
            if (std::meta::is_template(argument)) {
                shown = std::meta::parent_of(argument);
            } else if (!std::meta::is_type(argument)) {
                shown = std::meta::dealias(std::meta::remove_cvref(std::meta::type_of(argument)));
                if (std::meta::is_reflection_type(shown)) shown = std::meta::extract<std::meta::info>(argument);
            }
            if (shown != std::meta::info{} && std::meta::is_type(shown)) {
                walk.push_named(scope_brand_core_(shown), region);
            }
        }
    }
    return can_hide_type;
}

// The step of each walk that looks for a scope brand in a class: the walk of
// HoldsScopeBrand below and the walk of NamesCalls of foundation/core/Life.h.  A
// class lists each type that its name shows (list_shown_cores_).  A complete
// local class, and a complete class with an argument that can hide a type, list
// the core of each base and each member, from the one step of
// foundation/reflect/TypeComponents.h.  The walk names each type, and it asks a
// class whether it is complete only when it reads the class.  A local class
// whose state reflection does not show stops the build at the door of the
// engine.  The life of a call lists its name and its bodies as each other class
// does, because a class template can take the type of a member from them.
// Complexity: the template arguments of each class, and the members and bases of
// each class that the walk reads.
consteval void list_cores_(TypeWalk& walk, std::meta::info type, WalkRegion region) {
    bool const reads_members = list_shown_cores_(walk, type, region) || is_local_class_(type);
    if (!reads_members || !std::meta::is_complete_type(type)) return;
    for (::foundation::reflect::TypeNode const& part :
         walk.direct_parts(WalkNode{type, std::meta::info{}, region, true})) {
        walk.push_named(scope_brand_core_(part.type), region);
    }
}

// The scope brand of the call site of a life, and each other type as it is.  The
// name tells the call: the head of a scope door makes one name for each call site and
// one life of that name.  So a gate on the name finds each value of the life.
[[nodiscard]] consteval std::meta::info name_of_call_(std::meta::info type) {
    if (!::foundation::reflect::is_call_life(type)) return type;
    return std::meta::dealias(::foundation::reflect::template_argument_at(std::meta::remove_cv(type), 0));
}

// The predicate "a value of the type holds a scope brand" (scope brand), on
// the walk engine of foundation/core/TypeWalk.h.  With no brand, a hit is a
// class with no name that is a scope brand or names one (is_scope_brand_ of
// foundation/core/TypeParts.h).  With a brand, which is the name of a call
// (name_of_call_), a hit is that name or the life of it.  The step is list_cores_.
struct HoldsScopeBrand {
    std::meta::info brand{};

    // True when the class is a hit of this predicate.
    [[nodiscard]] consteval bool is_hit_(std::meta::info type) const {
        if (brand != std::meta::info{}) return name_of_call_(type) == brand;
        return !std::meta::has_identifier(type) && is_scope_brand_(type);
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        std::meta::info const type = scope_brand_core_(node.type);
        if (!is_class_or_union_(type)) return false;
        if (is_hit_(type)) return true;
        list_cores_(walk, type, node.region);
        return false;
    }
};

// True when a value of the type holds a value of a scope brand, of each call
// (HoldsScopeBrand with no brand).  The doors that hide the type of a value and
// keep the value past the call ask it: a CallRef and a thread that no frame
// joins.  The unit keeps the answer of each type that the walk reaches, and the
// answer of a closure is the union of the answers of its captures (the closure
// rule of foundation/core/TypeWalk.h).
[[nodiscard]] consteval bool holds_scope_brand_(std::meta::info type) {
    return !is_clear_named_root_<HoldsScopeBrand>(type, WalkRegion::first);
}

// True when a value of the type holds no value of the brand (gate).  A brand
// is new at each call site, so no kept answer serves it, and the walk runs
// with no kept answer, as names_brand of foundation/core/Choice.h does.  A
// type that is no class and no union, and a class whose name shows no type,
// need no walk.  The function is not a template, so no unit can specialize it
// and change what a gate admits, and the quarantine plugin reads one body.
// Complexity: linear in the distinct types that the walk reaches, at compile
// time only.
[[nodiscard]] consteval bool leaves_scope_(std::meta::info type, std::meta::info brand) {
    std::meta::info const bare_brand = name_of_call_(scope_brand_core_(brand));
    std::meta::info const core = scope_brand_core_(type);
    // The root step of HoldsScopeBrand, with no walk: these types list no part.
    if (!is_class_or_union_(core)) return true;
    if (name_of_call_(core) == bare_brand) return false;
    if (shows_no_type_(core)) return true;
    WalkNode const root{::foundation::reflect::bare_type(type), std::meta::info{}, WalkRegion::first, false};
    return !::foundation::core::detail::run_walk_from_(HoldsScopeBrand{bare_brand}, root);
}

}  // namespace detail

// A result that leaves the scope of the brand: void, or a type whose value
// holds no value of the brand (gate).  The gate of each scope mint, and the
// brand part of the result gate of each frame door and each scope door.
template <class Given, class Brand>
concept LeavesScope = std::is_void_v<Given> || detail::leaves_scope_(^^Given, ^^Brand);

namespace detail {

// The return type of a scope mint (head).  The class stops the build for a
// result that holds the brand of the mint.  The compiler checks the
// constraints of a function template before it reads the return type (the
// rule of CWG 2369, which the patched GCC 16 obeys), so the class runs only
// for a door whose gates admit the body.  A door that states
// LeavesScope in its gate refuses such a body by its gate and its deleted
// twins, and never reaches the class (neg_branded_scope_returns_local_class).
template <class Given, class Brand>
struct ScopeResult {
    static_assert(LeavesScope<Given, Brand>,
                  "scope_result_t: the result of a scope mint holds the brand of the mint, so a value of the brand "
                  "outlives the call: state LeavesScope in the gate of the door, and give a result that holds no "
                  "value of the scope, such as the number of an index");
    using type = Given;
};

}  // namespace detail

// The return type of a scope mint: Given, when it holds no value of the brand.  The
// class takes the name of the call (name_of_call_), because the rule brand-escape
// compares it with the scope brand that the head of the mint makes.
template <class Brand, class Given>
using scope_result_t = typename detail::ScopeResult<Given, typename[:detail::name_of_call_(^^Brand):]>::type;

}  // namespace foundation::core
