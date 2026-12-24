#pragma once

// zeroize_bytes(object) writes zero to each byte of a trivially copyable
// object with stores that the optimizer keeps.  zeroize_range(bytes) of
// foundation/core/Region.h writes zero to each byte of a View of bytes with
// the same kept clear, zeroize_storage_ below.  A key, a tag or a state of a
// keyed hash ends with them, so no copy of a secret stays in memory that a
// later read can see.  This header includes no header of a View, so the
// owners of the Region family can include it.
//
// A holder of a secret, such as fixy::Secret, clears its value after a move
// from it and at its end.  ClearsOnEnd<T> holds for each value that such a
// holder can clear: a trivially copyable value, which zeroize_bytes clears,
// or a class that states a clear door.  A clear door is a public
// member function named zeroize that carries the annotation clear_door, takes
// no argument, runs on an lvalue and does not throw.  clear_value(object)
// clears a value of either kind.  The reflection walk below reads the
// annotation, so no code of this header names a holder, and a holder names no
// type that it holds.
//
// A class whose value is a secret carries the annotation secret_payload, as
// fixy::Secret does.  HoldsSecret<T> holds for such a class and for each type
// that holds one by value.  Each typed release door of the base, such as the
// end of a Box or of a HeapArray, clears the bytes of a block of such a type
// with zeroize_storage_ before the block goes back, in an if constexpr, so
// each other type pays nothing.

#include <foundation/Platform.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/Refusal.h>

#include <cstddef>
#include <meta>
#include <type_traits>

namespace foundation::core {

namespace detail {

// Writes zero to count bytes from first with one memset, and then reads the
// bytes in an empty asm statement.  The operand of the statement has the type
// of an array of unknown bound of unsigned char, which GCC reads as an access
// of unknown length (the GCC manual, "Extended Asm").  Thus the stores of the
// memset stay live, also where the life of the object ends after the clear,
// and dead-store elimination keeps them.  The statement reads only the
// cleared bytes, so each other value stays in its register.  The bit cast
// gives the operand its pointer type with no reinterpret_cast.  The caller
// gives a first byte that is not null and a count that is not zero.
//
// The clear and its doors stay in their caller.  A count that GCC knows, of at
// most sixteen registers of the widest width of the level, takes its stores there
// with no call.  A longer count and a count of the run take one call of memset.  GCC
// chooses between the two itself, so the clear asks it nothing.
// Complexity: one memset of count bytes.
CRUCIBLE_INLINE void zeroize_storage_(void* first, std::size_t count) noexcept {
    __builtin_memset(first, 0, count);
    auto* const region = __builtin_bit_cast(unsigned char const(*)[], static_cast<void const*>(first));
    __asm__ __volatile__("" : : "m"(*region));
}

}  // namespace detail

// Writes zero to each byte of the object, with the kept clear of
// zeroize_storage_.  A const object does not convert to the void pointer of
// the clear, so it does not compile.  A constant evaluation writes nothing,
// because its bytes never reach memory that a later read can see.
// Complexity: one memset of sizeof(T) bytes.
template <typename T>
    requires std::is_trivially_copyable_v<T>
CRUCIBLE_INLINE constexpr void zeroize_bytes(T& object) noexcept {
    if !consteval {
        ::foundation::core::detail::zeroize_storage_(static_cast<void*>(__builtin_addressof(object)), sizeof(T));
    }
}

// The annotation of the clear door of a class: a public member function named
// zeroize that writes zero to each byte of the value that the class holds,
// with the kept clear of zeroize_bytes or zeroize_range.  The class states it
// on the function:
//
//     [[= ::foundation::core::clear_door{}]] constexpr void zeroize() & noexcept;
struct clear_door final {};

namespace detail {

// True when the class states one clear door: one public member function
// carries the annotation clear_door, and its name is zeroize.  A member whose
// constraint fails is no member of the class, so a door with a requires
// clause counts only where its constraint holds.  A class with two marked
// functions states no door, because a holder could not tell which one clears
// its value.  Complexity: linear in the members of the class.
[[nodiscard]] consteval bool states_one_clear_door_(std::meta::info type) {
    if (!std::meta::is_class_type(type) || !std::meta::is_complete_type(type)) return false;
    auto const members = std::meta::members_of(type, std::meta::access_context::unprivileged());
    std::size_t count = 0;
    bool is_named_zeroize = false;
    for (std::size_t index = 0; index < members.size(); ++index) {
        std::meta::info const member = members[index];
        if (!std::meta::is_function(member)) continue;
        if (!::foundation::reflect::carries_annotation(member, ^^clear_door)) continue;
        is_named_zeroize = ::foundation::reflect::has_identifier_named(member, "zeroize");
        ++count;
    }
    return count == 1 && is_named_zeroize;
}

}  // namespace detail

// True when the class states one clear door that a holder can call: a public
// member function zeroize with the annotation clear_door that takes no
// argument, runs on an lvalue and does not throw.  The holder calls it by its
// name, so no splice of a member reaches it.
template <typename T>
concept StatesClearDoor = std::is_class_v<T> && detail::states_one_clear_door_(^^T) && requires(T& object) {
    { object.zeroize() } noexcept;
};

// A value that a holder can clear after a move from it and at its end: a
// trivially copyable value, or a class that states a clear door.
template <typename T>
concept ClearsOnEnd = std::is_trivially_copyable_v<T> || StatesClearDoor<T>;

// Writes zero to each byte of the value: the kept clear of a trivially
// copyable value, or the clear door of its class.  A holder calls it after a
// move from the value and at the end of the value.  Complexity: one memset of
// the bytes of the value, or the cost of the door.
template <ClearsOnEnd T>
CRUCIBLE_INLINE constexpr void clear_value(T& object) noexcept {
    if constexpr (std::is_trivially_copyable_v<T>) {
        ::foundation::core::zeroize_bytes(object);
    } else {
        object.zeroize();
    }
}

namespace detail {

// True for a class that carries the annotation secret_payload of
// foundation/core/Equatable.h.  Such a class has the shape of a holder of a
// secret: no copy and no move of it is a plain copy of its bytes, and its end
// clears its value.  A class of a secret with a trivial copy, a trivial
// assignment or the trivial copy of its bytes stops the build here, as a
// linear class with no linear shape does (foundation/Linear.h).  So no reader
// of HoldsSecret gets an answer for it.  Complexity: constant.
[[nodiscard]] consteval bool is_secret_class_(std::meta::info type) {
    if (!::foundation::reflect::carries_annotation(type, ^^secret_payload)) return false;
    if (std::meta::is_trivially_copyable_type(type) || std::meta::is_trivially_copy_constructible_type(type)
        || std::meta::is_trivially_copy_assignable_type(type)) {
        ::foundation::reflect::refuse_at_compile_time(
            u8"secret_payload: a class carries the annotation secret_payload and has a trivial copy, so a copy of its "
            u8"bytes leaves a second secret in memory that no holder clears.  Delete its copy, and give it a move that "
            u8"clears the source and a destructor that clears the value, as fixy::Secret does.",
            type);
    }
    return true;
}

// The predicate "a value of the type holds a secret in its own bytes" on the
// walk engine of foundation/core/TypeWalk.h: a hit is a class of a secret, and
// the walk lists each value that a class holds (list_held_values_).  A pointer
// holds no secret by value.  A plain class holds none at a depth (states_secret
// of TypeParts), so it is clear with no walk and no kept answer.
struct HoldsSecretValue {
    static constexpr WalkRegion region = WalkRegion::first;

    [[nodiscard]] consteval bool is_free(WalkNode const& node) const {
        return node.may_read && is_class_or_union_(node.type) && is_plain_class_(node.type);
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        if (std::meta::is_array_type(node.type)) {
            walk.push_reached(std::meta::remove_all_extents(node.type), node.region);
            return false;
        }
        if (!is_class_or_union_(node.type)) return false;
        if (is_secret_class_(node.type)) return true;
        list_held_values_(walk, node, PlainPartRule::skips);
        return false;
    }
};

// True when a value of the type holds a secret, from the kept answers of the
// walk engine.  A reference holds none, and neither does a class that the unit
// only declares.  It is a function that is no template, so no unit can
// specialize what a gate admits.
[[nodiscard]] consteval bool holds_secret_(std::meta::info type) {
    if (std::meta::is_reference_type(type)) return false;
    std::meta::info const bare = std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(type)));
    if (!is_class_or_union_(bare) || !std::meta::is_complete_type(bare)) return false;
    return !is_clear_named_root_<HoldsSecretValue>(bare, HoldsSecretValue::region);
}

}  // namespace detail

// A type that holds a secret by value: a class that carries secret_payload,
// or a type with a base or a member, private ones too, that holds one, or an
// array of such elements, or an owner that keeps such an element in its own
// bytes.  A pointer and a reference hold no secret by value.  Each typed
// release door of the base clears the bytes of a block of such a type before
// the block goes back, so no byte of a secret stays in a free block.  The byte
// doors and the compares of the base refuse such a type
// (foundation/core/CopyElement.h, foundation/core/Equatable.h).  The walk runs
// one time for each type in a unit.
template <class T>
concept HoldsSecret = detail::holds_secret_(^^T);

}  // namespace foundation::core
