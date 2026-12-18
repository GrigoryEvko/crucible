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
// holder can clear: a trivially copyable value, which zeroize_bytes clears
// byte by byte, or a class that states a clear door.  A clear door is a public
// member function named zeroize that carries the annotation clear_door, takes
// no argument, runs on an lvalue and does not throw.  clear_value(object)
// clears a value of either kind.  The reflection walk below reads the
// annotation, so no code of this header names a holder, and a holder names no
// type that it holds.

#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>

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
// Complexity: one memset of count bytes.
inline void zeroize_storage_(void* first, std::size_t count) noexcept {
    __builtin_memset(first, 0, count);
    auto* const region = __builtin_bit_cast(unsigned char const(*)[], static_cast<void const*>(first));
    __asm__ __volatile__("" : : "m"(*region));
}

}  // namespace detail

// Writes zero to each byte of the object.  The writes are volatile, so the
// optimizer cannot drop a clear whose result no read uses.  The cast chain
// adds the volatile qualifier by implicit conversion and then narrows through
// a volatile void pointer, which keeps the qualifier all the way down without
// reinterpreting or casting away a qualifier.  A constant evaluation writes
// nothing, because its bytes never reach memory that a later read can see.
// Complexity: one write for each byte of T.
template <typename T>
    requires std::is_trivially_copyable_v<T>
constexpr void zeroize_bytes(T& object) noexcept {
    if !consteval {
        volatile T* const target = __builtin_addressof(object);
        volatile auto* const bytes = static_cast<volatile unsigned char*>(static_cast<volatile void*>(target));
        for (std::size_t index = 0; index < sizeof(T); ++index)
            bytes[index] = 0;
    }
}

// The annotation of the clear door of a class: a public member function named
// zeroize that writes zero to each byte of the value that the class holds,
// with the volatile clear of zeroize_bytes.  The class states it on the
// function:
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

// Writes zero to each byte of the value: the volatile clear of a trivially
// copyable value, or the clear door of its class.  A holder calls it after a
// move from the value and at the end of the value.  Complexity: one write for
// each byte of the value, or the cost of the door.
template <ClearsOnEnd T>
constexpr void clear_value(T& object) noexcept {
    if constexpr (std::is_trivially_copyable_v<T>) {
        ::foundation::core::zeroize_bytes(object);
    } else {
        object.zeroize();
    }
}

}  // namespace foundation::core
