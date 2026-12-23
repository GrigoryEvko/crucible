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
//   secret         the type holds a secret (HoldsSecret of
//                  foundation/core/Zeroize.h).  A copy of the bytes leaves a
//                  second secret in memory that no holder clears.
//   not_byte_copy  a copy, a move or the end of the element runs code, or the
//                  life of the element does not start with its bytes, or the
//                  element is const or volatile.
//   deleted_copy   the class is trivially copyable, and it deletes its copy or
//                  its assignment.  The language lets a memcpy copy it, and
//                  the class says that it has no copy.
//   borrow         the element holds the address of an object outside its own
//                  bytes (detail::holds_address_ of foundation/core/Choice.h):
//                  a borrow, or the word of an owner, such as the cell of a
//                  Box.  A copy of the bytes makes a second borrow with no tie
//                  to the owner, or a second owner of one object.
//   padded         a byte or a bit of the element has no name.  A copy of it
//                  brings a byte that no code wrote into a second object.  Each
//                  padding byte is a named member with the mark pad_part of
//                  foundation/core/Equatable.h.
//   byte_copy      each other type.
//
// The kinds stand in the order in which the rule asks them, so a type with two
// reasons gives the first one.  The secret stands first, because a class of a
// secret has no trivial copy (the shape rule of HoldsSecret), and each other
// order would name it not_byte_copy.
//
// Element in bytes
//   Some owners keep their elements in an array of bytes or in a union, such as
//   a FixedList, a OneOf and a HandoffSlot.  Each step of the rule reads the
//   type of the element and not the bytes (list_held_values_ of
//   foundation/core/TypeWalk.h), so an owner has the kind of its element.
//
// What the kind byte_copy does not tell
//   The kind tells that each byte has a name and a type.  It does not tell that
//   a constructor wrote each byte.  The slots of a FixedList past its count hold
//   no live element, and a copy of the list reads their bytes, as the defaulted
//   copy of the list does.  CompareElement and ByteImageable of
//   foundation/core/Algorithms.h refuse a FixedList, so such a byte reaches no
//   compare, no hash and no file through a door of the base.
//
// One answer for each type stays in copy_kind_v, so a unit walks the parts of
// a type one time for all the doors.  The answer runs at compile time, and no
// door tests an element at run time.

#include <foundation/ByteSeal.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/Number.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/core/Zeroize.h>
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

// The predicate "a byte of a value of the type has no name" on the walk engine
// of foundation/core/TypeWalk.h.  The walk asks each class that the value holds
// in its own bytes (list_held_values_), so an element of an owner is judged by
// its type, and no member of plain bytes hides its padding.
//
// Each member of a union holds each byte of the union, or a member that only
// fills it names the bytes after a shorter one: an array of bytes, such as the
// slots of a FixedList, or the zero words under an alternative of a small sum
// (ZeroWords of foundation/core/Choice.h).  A large sum fills nothing, so the
// bytes after its shorter alternative keep what an earlier value left there,
// and they have no name.
struct HoldsUnnamedByte {
    static constexpr WalkRegion region = WalkRegion::first;

    // True when an element of the type has a byte or a bit with no name that
    // the walk does not read: a leaf type with padding, such as a long double,
    // and an array of an empty class.
    [[nodiscard]] static consteval bool is_padded_leaf_(std::meta::info spelled) {
        std::meta::info const type = std::meta::remove_cv(std::meta::dealias(spelled));
        std::meta::info const element = std::meta::remove_cv(std::meta::dealias(std::meta::remove_all_extents(type)));
        if (is_class_or_union_(element)) return std::meta::is_array_type(type) && std::meta::is_empty_type(element);
        return !has_no_padding_bit_at(element);
    }

    // True for a member of a union that only fills it: an array of bytes, or
    // zero words.
    [[nodiscard]] static consteval bool is_fill_(std::meta::info spelled) {
        std::meta::info const type = std::meta::remove_cv(std::meta::dealias(spelled));
        if (std::meta::is_array_type(type))
            return is_byte_type_(std::meta::dealias(std::meta::remove_all_extents(type)));
        return std::meta::has_template_arguments(type) && std::meta::template_of(type) == ^^ZeroWords;
    }

    // True when a member of a union leaves a byte with no name: a bit-field, or
    // a member that is shorter than a union that no fill names.  A union with
    // no member names no byte.
    [[nodiscard]] static consteval bool has_gap_in_union_(std::meta::info type) {
        std::size_t const size = std::meta::size_of(type);
        std::size_t const count = member_count(type);
        bool is_filled = false;
        bool is_each_full = count != 0;
        for (std::size_t index = 0; index < count; ++index) {
            std::meta::info const part = member_type_at(type, index);
            if (member_is_bit_field_at(type, index) || is_padded_leaf_(part)) return true;
            bool const is_full = std::meta::size_of(part) == size;
            is_filled = is_filled || (is_full && is_fill_(part));
            is_each_full = is_each_full && is_full;
        }
        return !is_filled && !is_each_full;
    }

    // True when the bases and the members of a class leave a byte with no
    // name, read by their places.  An empty base and an empty member hold no
    // byte of the value, so a byte that no other part holds is a gap.
    [[nodiscard]] static consteval bool has_gap_in_class_(std::meta::info type) {
        std::size_t end = 0;
        std::size_t const bases = base_count(type);
        for (std::size_t index = 0; index < bases; ++index) {
            if (is_empty_base_at(type, index)) continue;
            if (base_offset_at(type, index) != end) return true;
            end += std::meta::size_of(base_type_at(type, index));
        }
        std::size_t const members = member_count(type);
        for (std::size_t index = 0; index < members; ++index) {
            std::meta::info const part = member_type_at(type, index);
            if (member_is_bit_field_at(type, index) || is_padded_leaf_(part)) return true;
            if (std::meta::is_empty_type(part)) continue;
            if (member_offset_at(type, index) != end) return true;
            end += std::meta::size_of(part);
        }
        return end != std::meta::size_of(type);
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        if (std::meta::is_array_type(node.type)) {
            walk.push_reached(std::meta::remove_all_extents(node.type), node.region);
            return false;
        }
        if (!is_class_or_union_(node.type) || std::meta::is_empty_type(node.type)) return false;
        bool const has_gap =
            std::meta::is_union_type(node.type) ? has_gap_in_union_(node.type) : has_gap_in_class_(node.type);
        if (has_gap) return true;
        list_held_values_(walk, node, PlainPartRule::lists);
        return false;
    }
};

// True when a byte or a bit of a value of the type has no name, from the kept
// answers of the walk engine.  An empty class has one byte, which has no name.
[[nodiscard]] consteval bool holds_unnamed_byte_(std::meta::info type) {
    if (HoldsUnnamedByte::is_padded_leaf_(type) || std::meta::is_empty_type(type)) return true;
    return !is_clear_named_root_<HoldsUnnamedByte>(type, HoldsUnnamedByte::region);
}

// The kind of T, in the order of the header comment.  Each step is an if
// constexpr of its own, so a type that an earlier step refuses pays for no
// later walk.  A scalar takes no walk.  A type with one representation for each
// value has no padding, so it skips the walk of the padding.  Complexity: at
// most three walks of the parts of T, at compile time.
template <class T>
[[nodiscard]] consteval CopyKind copy_kind_of_() {
    if constexpr (std::is_integral_v<T> || std::is_enum_v<T> || Float<T>) {
        return std::is_const_v<T> || std::is_volatile_v<T> ? CopyKind::not_byte_copy : CopyKind::byte_copy;
    } else if constexpr (HoldsSecret<T>) {
        return CopyKind::secret;
    } else if constexpr (std::is_const_v<T> || std::is_volatile_v<T> || !std::is_trivially_copyable_v<T>
                         || !std::is_trivially_destructible_v<T> || !std::is_implicit_lifetime_v<T>) {
        return CopyKind::not_byte_copy;
    } else if constexpr (!std::is_trivially_copy_constructible_v<T> || !std::is_trivially_copy_assignable_v<T>) {
        return CopyKind::deleted_copy;
    } else if constexpr (holds_address_(^^T)) {
        return CopyKind::borrow;
    } else if constexpr (std::has_unique_object_representations_v<T>) {
        return CopyKind::byte_copy;
    } else if constexpr (holds_unnamed_byte_(^^T)) {
        return CopyKind::padded;
    } else {
        return CopyKind::byte_copy;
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
