#pragma once

// The question if a body can wait.
//
// Some bodies run while their caller holds a thing that another thread waits for.  The
// body of a visit holds the places of the items that it reads, so the producer can find
// no room until the body returns.  The body of a lock holds the lock.  When such a body
// waits for the other thread, the two wait for each other, and no wake ends it.
//
//   ReachesNoWaitContext<Root>   true when no value of Root reaches a context that
//                                can wait
//
// Each door of the base that waits asks its context for an atom (foundation/effects/Effect.h):
//   - Block for a wait in the kernel.
//   - Div for a wait with no bound, such as a spin with no exit or a doze.
// So a body that reaches no context with one of the two calls no such door.  A spin that
// gives up asks for Nondet alone, because its budget ends it.  Thus a short spin with a
// budget stays legal in the body, and the row of the context tells the two apart.
//
// What stays open, because the walk reads the type of the body alone:
//   - A loop that a body writes by hand around a load of an atomic takes no context.
//   - A body can mint a context of its own.  The rule owners of the quarantine plugin lists
//     each function that does.
//   - A body can name a context of thread storage duration.
//   - A body can call a door that takes no context and waits inside of a source file.
// A context of static storage duration does not compile, because the source of each context
// states no_static_storage{} (foundation/TransferMarks.h).

#include <foundation/core/Frame.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/reflect/Members.h>

#include <cstddef>
#include <meta>
#include <type_traits>

namespace foundation::effects {

namespace detail {

// The predicate "a value of the root reaches a context that can wait", on the walk engine
// of foundation/core/TypeWalk.h.
//
// A hit is a context whose row holds Block or Div, a rostered source or a held
// source by value or behind a reference, a pointer or a borrow, and an erased
// object.  A context whose row holds neither atom is no hit, and the walk does
// not read its source: it lends no source (cap() of foundation/effects/Ctx.h)
// and no door that waits takes it.  A source by value is a hit, because a context of any
// row builds from it.  A pointer to void hides what it names, so it is a hit, as
// in the walk of an erased object (foundation/core/Frame.h), apart from the
// own pointers of a class of the base that states names_data_bytes{}.
//
// What a node lists: a pointer gives its target, an array its element, and a
// class each base and each member, and a member by reference its referent.  A
// class that is not plain gives each type argument too, because it can hold a
// value of an argument in bytes of its own.  A plain class can hold a context
// by value, so the walk reads its members as well.
struct ReachesWaitContext final {
    static constexpr ::foundation::core::detail::WalkRegion reached = ::foundation::core::detail::WalkRegion::first;

    // True for an execution context, whose row tells if it can wait.
    [[nodiscard]] static consteval bool is_ctx_type_(std::meta::info type) {
        return std::meta::has_template_arguments(type) && std::meta::template_of(type) == ^^Ctx;
    }

    // True for a source of a context that can wait.
    [[nodiscard]] static consteval bool is_wait_source_(std::meta::info type) {
        return is_rostered_context(type) || is_held_source(type);
    }

    // True for a context whose row holds Block or Div.
    [[nodiscard]] static consteval bool can_wait_(std::meta::info context) {
        std::meta::info const row = std::meta::dealias(
            ::foundation::reflect::member_named_in(context, std::meta::access_context::current(), "row_type"));
        return row_contains(row, Effect::Block) || row_contains(row, Effect::Div);
    }

    // A class with no part reaches nothing, unless it is a context or a
    // source itself.
    [[nodiscard]] consteval bool is_free(::foundation::core::detail::WalkNode const& node) const {
        return ::foundation::core::detail::is_class_or_union_(node.type) && node.may_read && !is_ctx_type_(node.type)
            && !is_wait_source_(node.type)
            && std::meta::is_convertible_type(std::meta::add_pointer(node.type),
                                              ^^::foundation::core::detail::NoPartTest);
    }

    [[nodiscard]] consteval bool visit(::foundation::core::detail::TypeWalk& walk,
                                       ::foundation::core::detail::WalkNode const& node) const {
        namespace core = ::foundation::core::detail;
        std::meta::info const type = node.type;
        if (std::meta::is_pointer_type(type)) {
            std::meta::info const target = std::meta::remove_pointer(type);
            if (std::meta::is_void_type(target)) return true;
            if (!std::meta::is_function_type(target)) walk.push_reached(target, reached);
            return false;
        }
        if (std::meta::is_array_type(type)) {
            walk.push_reached(std::meta::remove_all_extents(type), reached);
            return false;
        }
        if (!core::is_class_or_union_(type)) return false;
        if (is_ctx_type_(type)) return can_wait_(type);
        if (is_wait_source_(type)) return true;
        bool const is_closure = core::is_closure_class_(type);
        if (!is_closure && !(node.may_read && core::is_plain_class_(type))) {
            core::TypeParts const parts = walk.open(node);
            if (walk.is_stopped()) return true;
            core::PartRun const run = parts.run();
            for (std::size_t index = 0; index < parts.argument_count; ++index) {
                core::TypePart const part = run[index];
                if (!std::meta::is_function_type(part.type)) walk.push_reached(part.type, reached);
            }
        }
        core::HeldRun const held = walk.held_parts(node);
        if (walk.is_stopped()) return true;
        bool has_own_void_pointer = false;
        for (std::size_t index = 0; index < held.size(); ++index) {
            core::TypePart const part = held[index];
            if (part.has(core::PartFact::was_reference)) {
                walk.push_reached(part.type, reached);
                continue;
            }
            if (std::meta::is_pointer_type(part.type)
                && std::meta::is_void_type(std::meta::remove_pointer(part.type))) {
                has_own_void_pointer = true;
            } else {
                walk.push_held(part, reached);
            }
        }
        if (!has_own_void_pointer) return false;
        return is_closure || !std::meta::is_convertible_type(std::meta::add_pointer(type), ^^core::DataBytesTest);
    }
};

}  // namespace detail

// True when no value of Root reaches a context that can wait.  A door that holds places or
// a lock asks it of its body, and a lock asks it of its data.
// The concept takes the type alone, so the compiler keeps one answer for each
// body type.  Complexity: linear in the distinct types that Root reaches, at
// compile time only.
template <class Root>
concept ReachesNoWaitContext = ::foundation::core::detail::is_clear_named_root_<detail::ReachesWaitContext>(
    ^^std::remove_cvref_t<Root>, ::foundation::core::detail::WalkRegion::first);

}  // namespace foundation::effects
