#pragma once

// The annotation that refuses a lifetime start over bytes, and the member
// that closes the two byte routes to a proof.
//
// A class can refuse a lifetime start while it stays implicit-lifetime.
// A value that must come only from its own doors, such as a count or a
// version, keeps a trivial copy constructor so that the ABI passes it in a
// register, and that trivial constructor makes it implicit-lifetime.  Such a
// class carries the annotation no_start_over_bytes.  The checked lifetime
// start of foundation/Lifetime.h refuses the class wherever it sits: alone,
// in an array, as a base or as a member.
//
// This header holds only these types, so that a class can carry the
// annotation without the <memory> that the checked lifetime start includes.
// It also holds the mark closed_tag of the Choice family, which the checked
// lifetime start refuses in the same way, and the three marks of a function
// that the quarantine plugin reads.

#include <foundation/Platform.h>

namespace foundation::core {

// The mark of a class whose bytes hold the tag of a sum: a word that names
// one alternative of a closed set, and of the union of the alternatives that
// such a tag names.  A copy of bytes can write a tag outside that set, so no
// copy of bytes makes a value that holds a marked class.  The quarantine
// plugin refuses std::bit_cast, __builtin_bit_cast, memcpy, a pointer to
// bytes that can write such a type, and a member of a different union into
// such a type (utils/tools/quarantine/library.cpp, the closed tags).  The
// walk of the Scalar family (foundation/core/Scalar.h) and
// the checked lifetime start (foundation/Lifetime.h) refuse it.  Each class
// that holds the tag of a sum slot of foundation/core/Choice.h carries the
// mark, so a sum on the slot of the family needs no mark of its own.
struct closed_tag final {};

// The mark of an enumeration whose each value of the underlying type is a
// valid value, such as the error number of the kernel: the enumerators name
// some values, and a number that no enumerator names is a value too.  The
// quarantine plugin refuses a cast of a number into an enumeration with
// enumerators, and it skips a marked enumeration
// (utils/tools/quarantine/expression.cpp, the casts into an enumeration).
// An exhaustive match over a marked enumeration keeps a default arm, because
// a value can name no enumerator.  A new mark is a reviewed change of the
// header that declares the enumeration.
struct open_values final {};

// The mark of a function of the base that frees or clears the storage of an
// object that ended, such as heap_release_ of foundation/core/Heap.h.  A
// pointer to void that can write is a view of the bytes of the object that it
// points into, and the quarantine plugin refuses such a view of a type that
// holds a closed tag (utils/tools/quarantine/library.cpp, the byte views).  The
// plugin reads each argument of a call of a marked function as an argument
// of an operator delete: the object ended before the call, so no code reads a
// tag that the function writes.  The plugin
// reads the mark only on a declaration in a base file.
struct free_door final {};

// The mark of the one function of the base that erases the type of the
// address of an object, mint_erased_address of foundation/core/CallRef.h.
// The quarantine plugin reads the conversion of each parameter of a marked
// function to a pointer to void as no view of bytes (the byte views),
// because the erased address keeps that pointer private, and only a door of
// detail gives the object back, as a reference to the type that its holder
// erased.  The rule owners refuses each use of that door outside the base.  The plugin reads the
// mark only on a declaration in a base file.
struct erasure_door final {};

// The mark of a door of the base that narrows a number on purpose, such as
// narrow, wrapping_narrow and saturating_narrow of foundation/core/Convert.h.
// The quarantine plugin gives no line of the rule narrowing-cast for a cast in
// the body of a marked function (utils/tools/quarantine/narrowing.cpp).  The
// plugin reads the mark only on a declaration in a base file.  A new mark is
// a reviewed change of the header that declares the function.
struct narrowing_door final {};

}  // namespace foundation::core

namespace foundation::lifetime {

// The annotation of a class whose lifetime must never start over bytes.
// Spell it on the class: struct [[=::foundation::lifetime::no_start_over_bytes{}]] X.
struct no_start_over_bytes {};

// The value of no_start_over_bytes_when<false>: an annotation that marks
// nothing.
struct may_start_over_bytes final {};

// The annotation value of a class template whose instances refuse a lifetime
// start over bytes only for some arguments, such as a Graded that names a door
// (foundation/algebra/Graded.h).
template <bool IsRefused>
inline constexpr auto no_start_over_bytes_when = may_start_over_bytes{};

template <>
inline constexpr auto no_start_over_bytes_when<true> = no_start_over_bytes{};

// A member that closes the two byte routes to the class that holds it, and
// keeps the call ABI of that class.
//
// std::bit_cast builds a trivially copyable class from bytes, and the
// checked lifetime start builds an implicit-lifetime class over bytes.
// Neither calls a constructor, so neither meets the door of a proof.  A
// proof that the ABI passes in a register keeps trivial copy and move
// constructors and a trivial destructor.  GCC also counts a class whose
// copies and moves are all deleted as trivially copyable.  Such a class
// holds one seal:
//
//     [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
//
// The assignments of the seal are user-provided, so the assignments of the
// class are not trivial, and the class is not trivially copyable.  The seal
// carries no_start_over_bytes, so the checked lifetime start refuses the
// class.  The copy and move constructors and the destructor of the seal are
// trivial, so the Itanium ABI still passes the class in registers.  The
// seal adds no byte, and a class that holds only a seal stays empty.  A
// class that holds a sealed member is sealed through that member, and a
// second seal in it can need a byte of its own.
struct[[= no_start_over_bytes{}]] byte_seal {
    constexpr byte_seal() noexcept = default;
    constexpr byte_seal(const byte_seal&) noexcept = default;
    constexpr byte_seal(byte_seal&&) noexcept = default;
    constexpr byte_seal& operator=(const byte_seal&) noexcept { return *this; }
    constexpr byte_seal& operator=(byte_seal&&) noexcept { return *this; }
    ~byte_seal() = default;
};

}  // namespace foundation::lifetime
