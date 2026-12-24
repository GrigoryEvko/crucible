#pragma once

// The rule of the elements of a byte door: which types a copy of bytes, a
// fill or a compare of bytes takes.
//
//   copy_kind_v<T>       the kind of T: byte_copy, or the reason why the bytes
//                        of an object of T are no copy of it
//   CopyElement<T>       an element that a public door copies as bytes
//   FillElement<T>       an element that a public door writes into a run
//   CompareElement<T>    an element whose equal is the compare of its bytes
//
// A door that copies bytes runs no code of the element and sees no owner.  So
// the rule refuses each type whose copy is more than its bytes, and each type
// whose bytes must not reach a second place:
//
//   secret         the type holds a secret.  A copy of the bytes leaves a second
//                  secret in memory that no holder clears.
//   not_byte_copy  a copy, a move or the end of the element runs code, or the
//                  life of the element does not start with its bytes, or the
//                  element is const or volatile.
//   deleted_copy   the class is trivially copyable, and it deletes its copy or
//                  its assignment.  The language lets a memcpy copy it, and
//                  the class says that it has no copy.
//   borrow         the element holds the address of an object outside its own
//                  bytes: a borrow, or the word of an owner, such as the cell of
//                  a Box.  A copy of the bytes makes a second borrow with no tie
//                  to the owner, or a second owner of one object.
//   padded         a byte or a bit of the element has no name.  A copy of it
//                  brings a byte that no code wrote into a second object.  Each
//                  padding byte is a named member with the mark pad_part of
//                  foundation/core/Equatable.h.
//   byte_copy      each other type.
//
// The kinds stand in the order in which the rule asks them, so a type with two
// reasons gives the first one.  The secret stands first, because a class of a
// secret has no trivial copy (check_secret_shape_ of
// foundation/core/TypeParts.h), and each other order would name it
// not_byte_copy.
//
// Record of the bytes
//   Each step of the rule asks the record of the bytes of the type
//   (foundation/core/ByteFacts.h), so the rule has no walk of its own.  Some
//   owners keep their elements in an array of bytes or in a union, such as a
//   FixedList, a OneOf and a HandoffSlot.  The record reads the type of the
//   element and not the bytes, so an owner has the kind of its element.
//
// What the kind byte_copy does not tell
//   The kind tells that each byte has a name and a type.  It does not tell that
//   a constructor wrote each byte.  The slots of a FixedList past its count hold
//   no live element, and a copy of the list reads their bytes, as the defaulted
//   copy of the list does.  CompareElement and ByteImageable of
//   foundation/core/Algorithms.h refuse a FixedList, so such a byte reaches no
//   compare, no hash and no file through a door of the base.
//
// One answer for each type stays in copy_kind_v, for all the doors.  The answer
// runs at compile time, and no door tests an element at run time.

#include <foundation/ByteSeal.h>
#include <foundation/core/ByteFacts.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/Number.h>
#include <foundation/core/TypeParts.h>
#include <foundation/reflect/Annotation.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

// The reason of the deleted overload of each door that copies or fills bytes.
// The overload takes the kind of the element as its template parameter Kind, so
// GCC prints that kind beside the text.
#define CRUCIBLE_COPY_ELEMENT_REFUSAL                                                                                 \
    "the door copies the bytes of the element, and the kind of the element (Kind) refuses that.  secret: the copy "   \
    "leaves a second secret that no holder clears.  not_byte_copy: the copy or the end of the element runs code.  "   \
    "deleted_copy: the class deletes its copy or its assignment.  borrow: the element holds an address, so the copy " \
    "is a second borrow with no tie to the owner, or a second owner.  padded: a byte of the element has no name, so " \
    "make each padding byte a member with the mark pad_part"

namespace foundation::core {

// The kind of an element for the byte doors (the kinds).
enum class CopyKind : std::uint8_t {
    secret = 0,
    not_byte_copy = 1,
    deleted_copy = 2,
    borrow = 3,
    padded = 4,
    byte_copy = 5,
};

namespace detail {

// The kind of T, in the order of the header comment.  A scalar takes no record.
// Each other type has one, and each step asks it.  Complexity: one read of the
// record of T, which the unit derives one time for each class.
template <class T>
[[nodiscard]] consteval CopyKind copy_kind_of_() {
    if constexpr (std::is_integral_v<T> || std::is_enum_v<T> || Float<T>) {
        return std::is_const_v<T> || std::is_volatile_v<T> ? CopyKind::not_byte_copy : CopyKind::byte_copy;
    } else {
        ByteFacts const facts = read_byte_facts_(^^T);
        if (facts.comes_from(ByteSource::secret)) return CopyKind::secret;
        if (std::is_const_v<T> || std::is_volatile_v<T>) return CopyKind::not_byte_copy;
        if (facts.movement < ByteMovement::deleted_copy) return CopyKind::not_byte_copy;
        if (facts.movement == ByteMovement::deleted_copy) return CopyKind::deleted_copy;
        if (facts.holds(ByteKind::address | ByteKind::borrow | ByteKind::owner)) return CopyKind::borrow;
        return facts.holds(ByteKind::unnamed_padding) ? CopyKind::padded : CopyKind::byte_copy;
    }
}

[[nodiscard]] consteval bool is_byte_copy_or_borrow_(CopyKind kind) {
    return kind == CopyKind::byte_copy || kind == CopyKind::borrow;
}

// The tests of a kind.  Each one takes the kind as its argument, and each one
// is one expression, so the refusal of a door that asks one names the kind of
// the element.  GCC names no operand of a disjunction that is false.
template <CopyKind Kind>
concept IsByteCopy = Kind == CopyKind::byte_copy;
template <CopyKind Kind>
concept IsByteCopyOrBorrow = is_byte_copy_or_borrow_(Kind);

}  // namespace detail

// The kept kind of T.
template <class T>
inline constexpr CopyKind copy_kind_v = detail::copy_kind_of_<T>();

// An element that a public door copies as bytes, such as copy() of
// foundation/core/Region.h.
template <class T>
concept CopyElement = detail::IsByteCopy<copy_kind_v<T>>;

// An element that a public door writes into each place of a run, such as
// fill().  A fill makes one more copy of the value for each element, so it
// refuses what a copy refuses.
template <class T>
concept FillElement = CopyElement<T>;

// An element whose equal is the compare of its bytes: an integer, an
// enumeration or a class whose own equality is the identity of its bytes
// (EqualsByBytes of foundation/core/Equatable.h), and a float or a double,
// because equal of the base compares the bits of a float.  A class whose own
// == reads only some of its bytes is no such element, and so is a pointer, a
// secret and an element with padding.
template <class T>
concept CompareElement = CopyElement<T> && (Float<T> || EqualsByBytes<T>);

namespace detail {

// An element that an owner of the base copies as bytes: a byte copy, or an
// element that holds an address.  Only an owner whose invariant covers the
// address names this concept, such as a ring whose cell hands an address from
// one thread to one other thread.  Each such owner states its reason beside the
// use.  The rule owners keeps each caller outside the base out of namespace
// detail.
template <class T>
concept ByteCopyElement = IsByteCopyOrBorrow<copy_kind_v<T>>;

// A signal: an empty class that a ring carries, such as the start signal of a
// pipeline.  Its one byte has no name, so its kind is padded, and an owner that
// admits a signal copies no byte of it.
template <class T>
concept SignalElement = std::is_empty_v<T> && copy_kind_v<T> == CopyKind::padded;

// True when the bytes of a value of the type hold the tag of a sum, such as the tag of an
// Option (closed_tag of foundation/ByteSeal.h).  Only a constructor of the sum writes that
// tag, so the quarantine plugin refuses a pointer to bytes that can write the value.  An
// owner that copies such an element keeps the type of the element in its copy.
// Complexity: linear in the parts of the type.
[[nodiscard]] consteval bool holds_sum_tag_at(std::meta::info spelled) {
    std::meta::info const type = std::meta::remove_cv(std::meta::remove_all_extents(std::meta::dealias(spelled)));
    if (!is_class_or_union_(type)) return false;
    if (::foundation::reflect::carries_annotation(type, ^^closed_tag)) return true;
    std::size_t const bases = base_count(type);
    for (std::size_t index = 0; index < bases; ++index)
        if (holds_sum_tag_at(base_type_at(type, index))) return true;
    std::size_t const members = member_count(type);
    for (std::size_t index = 0; index < members; ++index)
        if (holds_sum_tag_at(member_type_at(type, index))) return true;
    return false;
}
template <class T>
inline constexpr bool holds_sum_tag_v = holds_sum_tag_at(^^T);

}  // namespace detail

}  // namespace foundation::core
