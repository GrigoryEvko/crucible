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
//     LeavesScope walks the type of the result.  The walk reads the template
//     arguments of each class at each depth, the captures of a closure, and
//     the bases and the members of a complete local class.  So a closure that
//     captures an index of the brand, and a local class with a field of the
//     brand, do not leave the scope.  A class of a namespace cannot name a
//     scope brand in a member, because only the body of a scope mint can name
//     its brand, so the walk reads no member of such a class.  A value that a
//     type erases, such as a function object that captures an index, holds no
//     brand in its type, and the erase doors refuse a scope brand
//     (HoldsNoScopeBrand of foundation/core/CallRef.h, and rule 4 of
//     foundation/Closure.h for the body of a thread that no frame joins).

#include <foundation/Brand.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>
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

// The predicate "a value of the type holds a scope brand" (scope brand), on
// the walk engine of foundation/core/TypeWalk.h.  With no brand, a hit is a
// class with no name that is a scope brand or names one (is_scope_brand_ of
// foundation/core/TypeParts.h).  With a brand, a hit is that brand alone.  A
// class lists the core of each type argument (scope_brand_core_), and a
// complete local class lists the core of each base and each member, from the
// one step of foundation/reflect/TypeComponents.h.  The walk names each type,
// and it asks a class whether it is complete only when it reads the class.  A
// local class whose state reflection does not show stops the build at the
// door of the engine.  Complexity: the template arguments of each class, and
// the members and bases of each local class.
struct HoldsScopeBrand {
    std::meta::info brand{};

    // Lists the core of the type in the region.
    static consteval void push_core_(TypeWalk& walk, std::meta::info type, WalkRegion region) {
        walk.push_named(scope_brand_core_(type), region);
    }

    // True when the class is a hit of this predicate.
    [[nodiscard]] consteval bool is_hit_(std::meta::info type) const {
        if (brand != std::meta::info{}) return type == brand;
        return !std::meta::has_identifier(type) && is_scope_brand_(type);
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        namespace refl = ::foundation::reflect;
        std::meta::info const type = scope_brand_core_(node.type);
        if (!std::meta::is_class_type(type)) return false;
        if (is_hit_(type)) return true;
        if (std::meta::has_template_arguments(type)) {
            for (refl::TypeNode const& argument : refl::argument_components_of(refl::TypeNode{type, false})) {
                if (!argument.is_value_argument) push_core_(walk, argument.type, node.region);
            }
        }
        if (!std::meta::is_complete_type(type) || !is_local_class_(type)) return false;
        for (refl::TypeNode const& part : walk.direct_parts(WalkNode{type, std::meta::info{}, node.region, true})) {
            push_core_(walk, part.type, node.region);
        }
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
// type that is no class, and a class with no template argument that no
// function defines, need no walk.  The function is not a template, so no unit
// can specialize it and change what a gate admits, and the quarantine plugin
// reads one body.  Complexity: linear in the distinct types that the walk
// reaches, at compile time only.
[[nodiscard]] consteval bool leaves_scope_(std::meta::info type, std::meta::info brand) {
    std::meta::info const bare_brand = scope_brand_core_(brand);
    std::meta::info const core = scope_brand_core_(type);
    // The root step of HoldsScopeBrand, with no walk: a type that is no class
    // holds no brand, and a class with no template argument that no function
    // defines lists no part.
    if (!std::meta::is_class_type(core)) return true;
    if (core == bare_brand) return false;
    if (!std::meta::has_template_arguments(core) && !(std::meta::is_complete_type(core) && is_local_class_(core))) {
        return true;
    }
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

// The return type of a scope mint: Given, when it holds no value of the brand.
template <class Brand, class Given>
using scope_result_t = typename detail::ScopeResult<Given, Brand>::type;

}  // namespace foundation::core
