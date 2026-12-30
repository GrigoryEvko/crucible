#pragma once

// The Scalar family: the copy of a value from the bits of another value,
// and the checked enumerator of an underlying value.
//
//   enum_from<E>(raw)    the enumerator of a closed E whose value is raw, or
//                        no value.  For an open E, the value raw itself
//   decode<To>(source)   a To with the bits of source, or no value when a
//                        bool of To would hold a byte other than 0 or 1, a
//                        closed enumeration of To would hold a value that
//                        names no enumerator, or a part of To with a niche
//                        would hold its empty value
//   bit_cast<To>(source) a To with the bits of source, with no check: each
//                        bit pattern is a value of a BitValid To
//   for_each_field(object, visit)
//                        visit(field) for each non-static data member of a
//                        class, in the order of the declarations.  The class
//                        hides no state, or it is plain (FieldWalkable)
//   for_each_base(object, visit)
//                        visit(base) for each direct base subobject of a
//                        FieldWalkable class, in the order of the
//                        declarations
//   PaddedListFits<T, Count>
//                        a list of Count elements of T holds no list of more
//                        than padded_list_limit elements with a padding bit
//                        that GCC clears, at each depth.  Each list template
//                        of the base checks it in its body
//
// A part that declares a niche (Choice.h) has an empty value that no valid
// value holds, such as the reserved value of an id.  decode gives no value
// for those bytes, so the bytes of a file or of the wire never make such a
// value, and Option::some never sees one.  The test reads only a bool, and
// no empty value and no key of the niche.
//
// std::bit_cast copies the bits into each type.  A bool from a byte other
// than 0 or 1 is undefined behavior, and the result then changes with the
// optimization level.  An enumeration with a fixed underlying type holds
// each value of that type, so a value that names no enumerator is not
// undefined behavior.  But a switch over the enumerators does not handle
// that value.  decode does a check of each such byte before it makes a To.
// So a To that decode gives holds only values that the program can name,
// and no bool with a byte other than 0 or 1 ever exists.
//
// An enumeration with no enumerator, such as std::byte, is a strong
// integer.  Each value of its underlying type is valid, and decode reads it
// as an integer.  enum_from refuses such an enumeration, because no
// enumerator can be its result.
//
// An enumeration with the mark open_values of foundation/ByteSeal.h is open:
// its enumerators name some values, and each other value of its underlying
// type is a value too, such as an error number of a newer kernel.  Each
// other enumeration with an enumerator is closed.  decode reads an open
// enumeration as an integer, so an open enumeration with no niche is bit
// valid, and bit_cast makes it with no check.  enum_from of an open
// enumeration is total, so it gives the value and no Option.
//
// The underlying type bool is no integer here.  decode checks the byte of each
// enumeration over bool as it checks the byte of a bool, also of an open one and
// of one with no enumerator, and no such enumeration is bit valid.
//
// The enumerator set of each enumeration is a variable template, so a unit
// evaluates the set of an enumeration only when it decodes one.  When the
// enumerators are one range with no gap, the check is one compare.  When
// they fit in 64 consecutive values, it is one compare and one bit test.
// Each other set is a binary search in a sorted table.
//
// decode walks the two types by reflection: their bases, their non-static
// data members and the elements of their arrays.  The walk refuses each
// part whose bytes are not its whole value: a pointer, a member pointer, a
// reference, a union, a bit-field, an empty class and a class whose values
// only its own constructors make (detail::is_plain_at).  An empty base holds
// no byte, and the walk skips it when each code can build it, such as a base
// of doors.  So decode makes no token, no key and no address.  The walk runs
// on the walk engine of foundation/core/TypeWalk.h, and it refuses a class
// that it cannot read, such as a class that the unit only declares.  A part
// of To with no bool, no enumeration and no niche gets no check, so a decode
// into such a type is the bit copy
// alone, and bit_cast is that copy for a To with no checked part.  The
// source has no padding bit: float and double are sources, and long double
// is not.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/core/ByteFacts.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/Owner.h>
#include <foundation/core/StatedValues.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail {

// The values of the enumerators of E, in ascending order, each value one
// time.  Two enumerators can share one value.
template <class E>
struct EnumeratorSet final {
    using Underlying = std::underlying_type_t<E>;
    static constexpr std::size_t declared = std::meta::enumerators_of(^^E).size();

    Underlying sorted[declared == 0 ? 1 : declared] = {};
    std::size_t count = 0;
};

// Collects the enumerators of E with an insertion sort.  The list of the
// enumerators is read one time, so a large enumeration costs no copy of the
// list for each enumerator.  Quadratic in the number of enumerators, at
// compile time only.
template <class E>
[[nodiscard]] consteval EnumeratorSet<E> make_enumerator_set() {
    using Underlying = std::underlying_type_t<E>;
    EnumeratorSet<E> set{};
    auto const enumerators = std::meta::enumerators_of(^^E);
    for (std::size_t index = 0; index < EnumeratorSet<E>::declared; ++index) {
        Underlying const value = static_cast<Underlying>(std::meta::extract<E>(enumerators[index]));
        std::size_t slot = 0;
        while (slot < set.count && set.sorted[slot] < value)
            ++slot;
        if (slot < set.count && set.sorted[slot] == value) continue;
        for (std::size_t later = set.count; later > slot; --later)
            set.sorted[later] = set.sorted[later - 1];
        set.sorted[slot] = value;
        ++set.count;
    }
    return set;
}

template <class E>
inline constexpr EnumeratorSet<E> enumerator_set = make_enumerator_set<E>();

// The bit of each enumerator in a mask of the 64 values from the lowest
// enumerator.  The caller makes sure that the highest enumerator is less
// than 64 values above the lowest.
template <class E>
[[nodiscard]] consteval std::uint64_t make_enumerator_mask() {
    using Unsigned = std::make_unsigned_t<std::underlying_type_t<E>>;
    EnumeratorSet<E> const& set = enumerator_set<E>;
    std::uint64_t mask = 0;
    for (std::size_t index = 0; index < set.count; ++index) {
        auto const offset = static_cast<unsigned>(
            static_cast<Unsigned>(static_cast<Unsigned>(set.sorted[index]) - static_cast<Unsigned>(set.sorted[0])));
        mask |= std::uint64_t{1} << offset;
    }
    return mask;
}

template <class E>
inline constexpr std::uint64_t enumerator_mask = make_enumerator_mask<E>();

// True when raw is the value of an enumerator of E.  Constant time for a
// set with no gap and for a set within 64 values.  Logarithmic in the
// number of enumerators for each other set.
template <class E>
[[nodiscard]] constexpr bool names_enumerator(std::underlying_type_t<E> raw) noexcept {
    using Underlying = std::underlying_type_t<E>;
    EnumeratorSet<E> const& set = enumerator_set<E>;
    if constexpr (EnumeratorSet<E>::declared == 0) {
        return false;
    } else if constexpr (std::same_as<Underlying, bool>) {
        return raw ? set.sorted[set.count - 1] : !set.sorted[0];
    } else {
        using Unsigned = std::make_unsigned_t<Underlying>;
        constexpr Unsigned lowest = static_cast<Unsigned>(enumerator_set<E>.sorted[0]);
        constexpr Unsigned span = static_cast<Unsigned>(
            static_cast<Unsigned>(enumerator_set<E>.sorted[enumerator_set<E>.count - 1]) - lowest);
        auto const offset = static_cast<Unsigned>(static_cast<Unsigned>(raw) - lowest);
        if constexpr (static_cast<std::size_t>(span) == enumerator_set<E>.count - 1) {
            return offset <= span;
        } else if constexpr (span < 64) {
            return offset <= span && ((enumerator_mask<E> >> offset) & std::uint64_t{1}) != 0;
        } else {
            std::size_t first = 0;
            std::size_t last = set.count;
            while (first < last) {
                std::size_t const middle = first + (last - first) / 2;
                if (set.sorted[middle] < raw) {
                    first = middle + 1;
                } else {
                    last = middle;
                }
            }
            return first < set.count && set.sorted[first] == raw;
        }
    }
}

// True when each value of a field of Width bits is a value of E: the
// enumerators hold each number from 0 to 2^Width - 1, or E is open, so each
// number of its underlying type is a value.  The set of the values holds each
// value one time, so a count of the values in that range decides.  A width of
// 0, a width of 64 or more, and a width that the underlying type cannot hold
// give false.  Linear in the number of enumerators, at compile time only.
template <class E, std::size_t Width>
[[nodiscard]] consteval bool is_full_field() {
    using Underlying = std::underlying_type_t<E>;
    constexpr std::size_t value_bits = sizeof(Underlying) * 8 - (std::is_signed_v<Underlying> ? 1 : 0);
    if constexpr (Width == 0 || Width >= 64 || Width > value_bits) {
        return false;
    } else if constexpr (is_open_enumeration_at(^^E)) {
        return true;
    } else {
        using Unsigned = std::make_unsigned_t<Underlying>;
        constexpr std::uint64_t size = std::uint64_t{1} << Width;
        EnumeratorSet<E> const& set = enumerator_set<E>;
        std::uint64_t count = 0;
        for (std::size_t index = 0; index < set.count; ++index) {
            Underlying const value = set.sorted[index];
            bool is_negative = false;
            if constexpr (std::is_signed_v<Underlying>) is_negative = value < 0;
            if (!is_negative && static_cast<std::uint64_t>(static_cast<Unsigned>(value)) < size) ++count;
        }
        return count == size;
    }
}

// The value checks of decode and the search of the padded lists read the parts of
// a class with the index functions of foundation/core/Equatable.h: base_count,
// base_type_at, base_offset_at, member_count, member_type_at, member_offset_at
// and member_is_bit_field_at.  The three gates of the bytes of a type, is_plain_at,
// has_checked_leaf_at and has_no_padding_bit_at, ask the record of its bytes
// (foundation/core/ByteFacts.h).  has_only_public_state asks about the access of a
// member, so it runs on the walk engine of foundation/core/TypeWalk.h.

// Calls visit with the non-static data member at Index of object, the
// private members too.  The member goes into the call directly, so a
// bit-field binds to a temporary that lives for the call.
template <std::size_t Index, class T, class Visit>
constexpr void visit_field_at_(T const& object, Visit& visit) noexcept {
    ::foundation::linear::call_lent(
        visit, object.[:std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unchecked())[Index]:]);
}

// The calls of for_each_field, one for each index, in order.  A class with
// no member gives an empty pack, and no call reads the two parameters.
template <class T, class Visit, std::size_t... Indexes>
constexpr void visit_fields_([[maybe_unused]] T const& object, [[maybe_unused]] Visit& visit,
                             std::index_sequence<Indexes...> /*indexes*/) noexcept {
    (visit_field_at_<Indexes>(object, visit), ...);
}

// The argument of the call of visit for the member and for the base at Index.
template <class T, std::size_t Index>
using member_argument_t = typename[:member_type_at(^^T, Index):] const&;
template <class T, std::size_t Index>
using base_argument_t = typename[:base_type_at(^^T, Index):] const&;

// True when the walk calls visit as const: the store gate refuses visit as it is, and each
// call takes a const visit (repeat_body_t of foundation/core/DoorGates.h).
template <class T, class Visit, std::size_t... Indexes>
[[nodiscard]] consteval bool visits_fields_as_const_(std::index_sequence<Indexes...> /*indexes*/) {
    return !StoresNoBorrowOutside<Visit&>
        && (std::is_const_v<repeat_body_t<Visit, member_argument_t<T, Indexes>>> && ...);
}
template <class T, class Visit, std::size_t... Indexes>
[[nodiscard]] consteval bool visits_bases_as_const_(std::index_sequence<Indexes...> /*indexes*/) {
    return !StoresNoBorrowOutside<Visit&>
        && (std::is_const_v<repeat_body_t<Visit, base_argument_t<T, Indexes>>> && ...);
}

// The type through which for_each_field and for_each_base call visit, one type for each part.
template <class T, class Visit>
using field_visit_t =
    std::conditional_t<visits_fields_as_const_<T, Visit>(std::make_index_sequence<member_count(^^T)>{}),
                       std::remove_reference_t<Visit> const, std::remove_reference_t<Visit>>;
template <class T, class Visit>
using base_visit_t = std::conditional_t<visits_bases_as_const_<T, Visit>(std::make_index_sequence<base_count(^^T)>{}),
                                        std::remove_reference_t<Visit> const, std::remove_reference_t<Visit>>;

// Calls visit with the direct base subobject at Index of object, a private
// base too.  The splice of a base names the subobject of the base, as a cast
// to the base type does, with no check of the access.
template <std::size_t Index, class T, class Visit>
constexpr void visit_base_at_(T const& object, Visit& visit) noexcept {
    ::foundation::linear::call_lent(visit,
                                    object.[:std::meta::bases_of(^^T, std::meta::access_context::unchecked())[Index]:]);
}

// The calls of for_each_base, one for each index, in order.  A class with no
// base gives an empty pack, and no call reads the two parameters.
template <class T, class Visit, std::size_t... Indexes>
constexpr void visit_bases_([[maybe_unused]] T const& object, [[maybe_unused]] Visit& visit,
                            std::index_sequence<Indexes...> /*indexes*/) noexcept {
    (visit_base_at_<Indexes>(object, visit), ...);
}

// True when the class or enumeration declares a niche: niche<T> is a
// specialization, which carries no annotation UndeclaredNiche.  A class
// states its niche only with the members of its own definition, and only
// foundation/core/Choice.h specializes niche, so each unit that names the
// type sees the same answer.
[[nodiscard]] consteval bool declares_niche_at(std::meta::info type) {
    if (!std::meta::is_class_type(type) && !std::meta::is_enum_type(type)) return false;
    return !::foundation::reflect::carries_annotation(std::meta::substitute(^^niche, {type}), ^^UndeclaredNiche);
}

// The gates of the bytes of a type ask the record of foundation/core/ByteFacts.h.
// A class that the unit only declares, and a class that hides its state, give
// the answer no (fail closed), and the build goes on.  The gates gate doors
// only, so a unit that only declares a class gets a refusal, and no other code.

// The element of an array type, or the type itself, with no alias and no cv
// qualifier.
[[nodiscard]] consteval std::meta::info element_or_self_(std::meta::info spelled) {
    std::meta::info const type = std::meta::remove_cv(std::meta::dealias(spelled));
    if (!std::meta::is_array_type(type)) return type;
    return std::meta::remove_cv(std::meta::dealias(std::meta::remove_all_extents(type)));
}

// The size of one element when an object of the type is one run of elements: an array, or a
// class whose only part with a byte is such a run, such as a FixedArray.  Each other type gives
// 0.  Complexity: linear in the parts of each class on the way to the array.
[[nodiscard]] consteval std::size_t run_element_bytes_(std::meta::info spelled) {
    std::meta::info const type = std::meta::remove_cv(std::meta::dealias(spelled));
    if (std::meta::is_array_type(type)) return std::meta::size_of(element_or_self_(type));
    if (!std::meta::is_class_type(type) || !std::meta::is_complete_type(type)) return 0;
    std::meta::info part{};
    std::size_t count = member_count(type);
    if (count == 1) part = member_type_at(type, 0);
    for (std::size_t index = 0; index < base_count(type); ++index) {
        if (is_empty_base_at(type, index)) continue;
        part = base_type_at(type, index);
        ++count;
    }
    return count == 1 ? run_element_bytes_(part) : 0;
}

// True when the bytes of a value of the type are the whole value: each leaf
// is an integer, a floating value, a bool or an enumeration, or a vector or a
// complex number of them, in an array or a class at each depth.  A part of type
// std::nullptr_t has one value, so it changes nothing.  The answer is no for each
// of these:
//   - A pointer, a member pointer and a reference, whose bits are an address,
//     and each word of a borrow, of an owner or of a handle.
//   - A union, whose active member the bytes do not tell, and the tag of a sum.
//   - A named bit-field, which has no byte offset.
//   - An empty class as the whole type or as a member: its value is its type
//     alone.  An empty base holds no byte, and a base that each code can build,
//     such as a base of doors, changes nothing.
//   - A value that only a door makes: a class with the mark
//     no_start_over_bytes, and a class that holds a token.
//   - A class with a table pointer, which no member shows.  A copy of foreign
//     bytes would forge the address of the code that a call runs.
//   - A type with no value bit, such as std::nullptr_t.
//   - A class that the unit only declares, and a class that hides its state.
// A closure is a class whose captures are its members.  Complexity: one read of
// the record of the type.
[[nodiscard]] consteval bool is_plain_at(std::meta::info spelled) {
    std::meta::info const type = element_or_self_(spelled);
    if (std::meta::is_arithmetic_type(type) || std::meta::is_enum_type(type)) return true;
    if (!std::meta::is_object_type(type) || std::meta::is_union_type(type)) return false;
    if (std::meta::is_class_type(type) && (!std::meta::is_complete_type(type) || std::meta::is_empty_type(type))) {
        return false;
    }
    ByteFacts const facts = read_each_byte_facts_(type);
    if (!facts.stops.is_empty() || !facts.shapes.is_empty() || facts.comes_from(ByteSource::sealed)) return false;
    return facts.holds(ByteKind::any_value | ByteKind::checked_value | ByteKind::real_value)
        && !facts.holds(ByteKind::address | ByteKind::borrow | ByteKind::owner | ByteKind::handle
                        | ByteKind::alternative | ByteKind::sum_tag | ByteKind::slot);
}

// True when each bit of a value of the type has a name.  The gates of decode and
// bit_cast ask it of their source, together with is_plain_at.  A float and a
// double have no other bit, and a long double of x86_64 has 80 value bits in 16
// bytes.  The answer is no for a class whose bytes the record cannot tell: a class
// that the unit only declares, a class that hides its state, a class with a table
// pointer, and a union with no mark, whose shorter member leaves bits that no code
// wrote.  Complexity: one read of the record of the type.
//
// Two equal values can still have different bytes.  A float has two zeros, and a
// slot of a list past its count can keep an earlier element.
[[nodiscard]] consteval bool has_no_padding_bit_at(std::meta::info spelled) {
    std::meta::info const type = element_or_self_(spelled);
    if ((std::meta::is_class_type(type) || std::meta::is_union_type(type)) && !std::meta::is_complete_type(type)) {
        return false;
    }
    ByteFacts const facts = read_each_byte_facts_(type);
    return facts.stops.is_empty() && !facts.holds(ByteKind::unnamed_padding);
}

// The bytes of each scalar part of the type, or 0 when two parts have different sizes.
// size is the answer for the parts before the type, and kNoPart stands before the first
// one.  A class with no part changes nothing.  Complexity: linear in the number of
// subobject declarations that the walk reaches.
inline constexpr std::size_t kNoPart = ~std::size_t{0};
[[nodiscard]] consteval std::size_t size_of_parts_at(std::meta::info spelled, std::size_t size) {
    std::meta::info const type = element_or_self_(spelled);
    if (!std::meta::is_class_type(type)) {
        std::size_t const own = std::meta::size_of(type);
        return size == kNoPart || size == own ? own : 0;
    }
    std::meta::access_context const unchecked = std::meta::access_context::unchecked();
    auto const bases = std::meta::bases_of(type, unchecked);
    for (std::size_t index = 0; index < bases.size(); ++index) {
        size = size_of_parts_at(std::meta::type_of(bases.data()[index]), size);
    }
    auto const members = std::meta::nonstatic_data_members_of(type, unchecked);
    for (std::size_t index = 0; index < members.size(); ++index) {
        size = size_of_parts_at(std::meta::type_of(members.data()[index]), size);
    }
    return size;
}

// True when the scalar parts of the type have one size, such as the parts of a class of
// words.  A fill asks it, because GCC copies such a class with no wait (fill_units_ of
// foundation/core/Region.h).
[[nodiscard]] consteval bool has_parts_of_one_size_at(std::meta::info spelled) {
    return size_of_parts_at(spelled, kNoPart) != 0;
}

// True when the clear of padding of GCC writes no bit of a value of the type
// (__builtin_clear_padding, -ftrivial-auto-var-init=zero).  The walk follows the
// rule of the compiler, which is no fact of the record:
//   - A bit of a union is padding only when it is padding in each member.  So a
//     union has no such bit when one member that is no bit-field fills it and
//     has none, such as the slots of a FixedList (List.h).  Each other union
//     counts as padded, which is safe.
//   - An empty member holds no value bit, and a byte that no other part holds is
//     a gap of the class.  So the grade of a Tagged, which shares the place of
//     the value, adds none.
//   - A part in the tail padding of the part before it, and a class with a
//     virtual base, count as padded, which is safe.
//
// Each fixed list asks this of its element, and most elements get no other
// question about their bytes.  A record of each class on the way costs more than
// this walk, so the walk asks for none and keeps no answer.  It reads the lists
// of each class one time.  Linear in the number of subobject declarations that it
// reaches.
[[nodiscard]] consteval bool has_no_cleared_padding_at(std::meta::info spelled) {
    std::meta::info const type = element_or_self_(spelled);
    if (std::meta::is_integral_type(type) || std::meta::is_enum_type(type) || std::meta::is_pointer_type(type)
        || std::meta::is_reflection_type(type)) {
        return true;
    }
    bool const is_union = std::meta::is_union_type(type);
    if (!is_union && !std::meta::is_class_type(type)) return !kinds_of_leaf_(type).meets(ByteKind::unnamed_padding);
    std::meta::access_context const unchecked = std::meta::access_context::unchecked();
    auto const members = std::meta::nonstatic_data_members_of(type, unchecked);
    std::meta::info const* const member = members.data();
    std::size_t const bits = std::meta::size_of(type) * 8;
    if (is_union) {
        for (std::size_t index = 0; index < members.size(); ++index) {
            std::meta::info const part = std::meta::type_of(member[index]);
            if (!std::meta::is_bit_field(member[index]) && std::meta::size_of(part) * 8 == bits
                && has_no_cleared_padding_at(part)) {
                return true;
            }
        }
        return false;
    }
    // The first bit after the parts so far, which stand in the order of their
    // places.
    std::size_t end = 0;
    auto const bases = std::meta::bases_of(type, unchecked);
    for (std::size_t index = 0; index < bases.size(); ++index) {
        std::meta::info const base = bases.data()[index];
        std::meta::info const part = std::meta::type_of(base);
        if (std::meta::is_virtual(base)) return false;
        if (std::meta::is_empty_type(part)) continue;
        if (::foundation::reflect::bit_offset_of(base) != end || !has_no_cleared_padding_at(part)) return false;
        end += std::meta::size_of(part) * 8;
    }
    for (std::size_t index = 0; index < members.size(); ++index) {
        std::meta::info const part = std::meta::type_of(member[index]);
        bool const is_bit_field = std::meta::is_bit_field(member[index]);
        if (!is_bit_field && std::meta::is_empty_type(part)) continue;
        if (::foundation::reflect::bit_offset_of(member[index]) != end) return false;
        if (!is_bit_field && !has_no_cleared_padding_at(part)) return false;
        end += is_bit_field ? std::meta::bit_size_of(member[index]) : std::meta::size_of(part) * 8;
    }
    return end == bits;
}

// The product of two counts, or the largest count when the product does not
// fit.  A list that large is past each limit, so the overflow fails closed.
[[nodiscard]] consteval std::size_t saturated_count_product_(std::size_t left, std::size_t right) {
    std::size_t product = 0;
    return __builtin_mul_overflow(left, right, &product) ? ~std::size_t{0} : product;
}

// True when a search of the padded lists reads the parts of the class: a
// specialization of a class template, such as a FixedArray, or a class with
// no name.  A class with a name of its own is one element where an array
// holds it.  The list templates of the base check the lists of its members
// where the class names them.
[[nodiscard]] consteval bool holds_padded_lists_at(std::meta::info type) {
    return std::meta::has_template_arguments(type) || !std::meta::has_identifier(type);
}

[[nodiscard]] consteval std::size_t count_padded_list_at(std::meta::info spelled);

// The longest padded list of a list of COUNT elements of the type: COUNT
// times the elements of each array of the type, when the element at the end
// is a class or a union with a padding bit that GCC clears.  A list in that
// element is a list of the product of the counts.  An element that is no
// class gives 0, as does an element with no such padding bit.
[[nodiscard]] consteval std::size_t count_padded_elements_at(std::meta::info spelled, std::size_t count) {
    std::size_t total = count;
    std::meta::info leaf = std::meta::remove_cv(std::meta::dealias(spelled));
    for (; std::meta::is_array_type(leaf);
         leaf = std::meta::remove_cv(std::meta::dealias(std::meta::remove_extent(leaf)))) {
        total = saturated_count_product_(total, std::meta::extent(leaf));
    }
    if (!std::meta::is_class_type(leaf) && !std::meta::is_union_type(leaf)) return 0;
    if (has_no_cleared_padding_at(leaf)) return 0;
    std::size_t const inner = count_padded_list_at(leaf);
    return saturated_count_product_(total, inner == 0 ? 1 : inner);
}

// The count of the elements of the longest fixed list in a value of the type
// whose element is a class or a union with a padding bit that GCC clears, at
// each depth, or 0.  An array of arrays is one list of the product of the
// counts, and a list in an element of a list is a list of the product of the
// two counts.  Two lists of one class give the count of the longer one.  The
// search reads an array, and the bases and the members of a class that
// holds_padded_lists_at reads.  A type that GCC clears no bit of holds no
// such list, also when a member of its union holds one, and a reference holds
// none.  Linear in the subobject declarations that the walk reaches.
[[nodiscard]] consteval std::size_t count_padded_list_at(std::meta::info spelled) {
    std::meta::info const type = std::meta::remove_cv(std::meta::dealias(spelled));
    if (std::meta::is_array_type(type)) return count_padded_elements_at(type, 1);
    if (!std::meta::is_class_type(type) && !std::meta::is_union_type(type)) return 0;
    if (!holds_padded_lists_at(type) || has_no_cleared_padding_at(type)) return 0;
    std::size_t longest = 0;
    for (std::size_t index = 0; index < base_count(type); ++index) {
        if (is_empty_base_at(type, index)) continue;
        std::size_t const inner = count_padded_list_at(base_type_at(type, index));
        longest = inner > longest ? inner : longest;
    }
    for (std::size_t index = 0; index < member_count(type); ++index) {
        if (member_is_bit_field_at(type, index)) continue;
        std::size_t const inner = count_padded_list_at(member_type_at(type, index));
        longest = inner > longest ? inner : longest;
    }
    return longest;
}

// True when a value of the type can hold a byte that names no value: the
// type is or holds a bool, a closed enumeration, or a class or an
// enumeration that declares a niche.  A part with no such leaf gets no
// check.  The caller makes sure that the type is plain.  A class that the unit
// only declares, and a class that hides its state, hold such a byte (fail
// closed).  Complexity: one read of the record of the type.
[[nodiscard]] consteval bool has_checked_leaf_at(std::meta::info spelled) {
    std::meta::info const type = element_or_self_(spelled);
    if (type == ^^bool) return true;
    if (std::meta::is_enum_type(type)) return is_checked_enumeration_at(type);
    if (!std::meta::is_class_type(type)) return false;
    if (!std::meta::is_complete_type(type)) return true;
    ByteFacts const facts = read_each_byte_facts_(type);
    return facts.stops.meets(ByteStop::hidden_state) || facts.holds(ByteKind::checked_value);
}

// True when an enumerator of the enumeration has the value that the reflection
// names.  Complexity: linear in the enumerators.
[[nodiscard]] consteval bool names_value_at(std::meta::info enumeration, std::meta::info value) {
    auto const enumerators = std::meta::enumerators_of(enumeration);
    for (std::size_t index = 0; index < enumerators.size(); ++index) {
        if (std::meta::constant_of(enumerators[index]) == value) return true;
    }
    return false;
}

// E is no closed enumeration, or one of its enumerators has the value zero.
template <class E>
concept NamesZero = (!is_closed_enumeration_at(^^E)) || names_value_at(^^E, std::meta::reflect_constant(E{}));

// True when zero bytes name an enumerator in each closed enumeration of a value of
// the type, at each depth.  The caller makes sure that the type is complete and holds
// no union.  A gate can read it, because it is no template that a unit can
// specialize.  Complexity: linear in the parts and in the enumerators.
[[nodiscard]] consteval bool names_zero_throughout_at(std::meta::info spelled) {
    std::meta::info const type = element_or_self_(spelled);
    if (std::meta::is_enum_type(type)) {
        return std::meta::extract<bool>(std::meta::substitute(^^NamesZero, {type}));
    }
    if (!std::meta::is_class_type(type)) return true;
    for (std::size_t index = 0; index < base_count(type); ++index) {
        if (!names_zero_throughout_at(base_type_at(type, index))) return false;
    }
    for (std::size_t index = 0; index < member_count(type); ++index) {
        if (!names_zero_throughout_at(member_type_at(type, index))) return false;
    }
    return true;
}

// The predicate "the class hides state" of has_only_public_state: a hit is a
// base or a non-static data member that is not public, in the class or in a
// base at each depth, and a class that is not empty and shows no base and no
// member to reflection, also a specialization, such as a class that holds
// only an unnamed bit-field.  The visit compares the public lists of the class
// with its direct parts, and it lists each base.
struct HidesState {
    static constexpr WalkRegion region = WalkRegion::first;

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        ::foundation::reflect::TypeNodeList const parts = walk.direct_parts(node);
        if (walk.is_stopped()) return true;
        std::meta::info const type = node.type;
        if (parts.empty() && !std::meta::is_empty_type(type)) return true;
        std::size_t bases = 0;
        for (::foundation::reflect::TypeNode const& part : parts) {
            if (part.member == std::meta::info{}) ++bases;
        }
        auto const unprivileged = std::meta::access_context::unprivileged();
        if (std::meta::bases_of(type, unprivileged).size() != bases
            || std::meta::nonstatic_data_members_of(type, unprivileged).size() != parts.size() - bases) {
            return true;
        }
        for (::foundation::reflect::TypeNode const& part : parts) {
            if (part.member == std::meta::info{}) walk.push(WalkNode{part.type, std::meta::info{}, region, true});
        }
        return false;
    }

    // A class that the walk cannot read is a hit (fail closed).
    consteval void on_unreadable(WalkNode const& /*node*/) const noexcept {}
};

// True when each base of the class is public, and each non-static data
// member of the class and of each base at each depth is public.  Such a
// class hides no state in its members.  A type that is no class, a class
// that the walk cannot read, and a class whose state reflection does not
// show hide state (fail closed).  Complexity: one walk of the bases of each
// class in the unit, linear in the parts.
[[nodiscard]] consteval bool has_only_public_state(std::meta::info spelled) {
    std::meta::info const type = std::meta::remove_cv(std::meta::dealias(spelled));
    if (!std::meta::is_class_type(type)) return false;
    return is_clear_named_root_<HidesState>(type, HidesState::region);
}

// The bytes of a value of Size bytes.
template <std::size_t Size>
struct ByteImage final {
    unsigned char bytes[Size]{};
};

// The part of type T at offset, made from its bytes.  The caller makes sure
// that each bool and each enumeration of T holds a value, so the bit copy
// makes no bool with a byte other than 0 or 1.
template <class T, std::size_t Size>
[[nodiscard]] constexpr T read_part(ByteImage<Size> const& image, std::size_t offset) noexcept {
    ByteImage<sizeof(T)> part{};
    for (std::size_t index = 0; index < sizeof(T); ++index)
        part.bytes[index] = image.bytes[offset + index];
    return __builtin_bit_cast(T, part);
}

template <class T, std::size_t Size>
[[nodiscard]] constexpr bool holds_value_of(ByteImage<Size> const& image, std::size_t offset) noexcept;

template <class T, std::size_t Size, std::size_t... Base, std::size_t... Member>
[[nodiscard]] constexpr bool parts_hold_values(ByteImage<Size> const& image, std::size_t offset,
                                               std::index_sequence<Base...>, std::index_sequence<Member...>) noexcept {
    return (holds_value_of<typename[:base_type_at(^^T, Base):]>(image, offset + base_offset_at(^^T, Base)) && ...)
        && (holds_value_of<typename[:member_type_at(^^T, Member):]>(image, offset + member_offset_at(^^T, Member))
            && ...);
}

// True when the bytes at offset hold a value of each bool and each
// enumeration of T: each bool byte is 0 or 1, and each value of a closed
// enumeration names an enumerator.  An open enumeration and an enumeration
// with no enumerator take each value of their underlying type, so each one over
// bool takes the bytes 0 and 1.  The niche of T itself is the test of
// holds_value_of.
template <class T, std::size_t Size>
[[nodiscard]] constexpr bool holds_leaf_values_of(ByteImage<Size> const& image, std::size_t offset) noexcept {
    using Bare = std::remove_cv_t<T>;
    if constexpr (std::same_as<Bare, bool>) {
        return image.bytes[offset] <= 1;
    } else if constexpr (std::is_enum_v<Bare>) {
        if constexpr (!is_checked_enumeration_at(^^Bare)) {
            return true;
        } else if constexpr (!is_closed_enumeration_at(^^Bare)) {
            return image.bytes[offset] <= 1;
        } else if constexpr (is_enumeration_over_bool_at(^^Bare)) {
            return image.bytes[offset] <= 1 && names_enumerator<Bare>(image.bytes[offset] == 1);
        } else {
            return names_enumerator<Bare>(read_part<std::underlying_type_t<Bare>>(image, offset));
        }
    } else if constexpr (std::is_array_v<Bare>) {
        using Element = std::remove_extent_t<Bare>;
        for (std::size_t index = 0; index < std::extent_v<Bare>; ++index) {
            if (!holds_value_of<Element>(image, offset + index * sizeof(Element))) return false;
        }
        return true;
    } else {
        return parts_hold_values<Bare>(image, offset, std::make_index_sequence<base_count(^^Bare)>{},
                                       std::make_index_sequence<member_count(^^Bare)>{});
    }
}

// True when the bytes at offset hold a value of T: each bool and each
// enumeration holds a value, and a part that declares a niche does not hold
// its empty value, which no valid value holds.  The parts come first, so the
// bit copy of a part with a niche makes no bool with a byte other than 0 or
// 1.  Linear in the number of checked leaves of T.
template <class T, std::size_t Size>
[[nodiscard]] constexpr bool holds_value_of(ByteImage<Size> const& image, std::size_t offset) noexcept {
    using Bare = std::remove_cv_t<T>;
    if constexpr (!has_checked_leaf_at(^^Bare)) {
        return true;
    } else if constexpr (declares_niche_at(^^Bare)) {
        return holds_leaf_values_of<Bare>(image, offset)
            && !NicheRead<Bare>::holds_empty(read_part<Bare>(image, offset));
    } else {
        return holds_leaf_values_of<Bare>(image, offset);
    }
}

}  // namespace detail

// The most elements of a fixed list whose element holds a padding bit that
// GCC clears.  With -ftrivial-auto-var-init=zero, GCC clears each padding
// hole of each element of such a list in an automatic object with a store of
// its own, and it makes no loop of the stores.  Make each padding byte a
// named member of the element, and the list then gets no such store.
inline constexpr std::size_t padded_list_limit = 63;

// A fixed list of Count elements of T whose longest padded list holds
// padded_list_limit elements or fewer (detail::count_padded_elements_at).
// An element with no padding bit that GCC clears passes at each count.  Each
// list template of the base checks it in its body, so each list that a unit
// completes passes it.
template <class T, std::size_t Count>
concept PaddedListFits = detail::count_padded_elements_at(^^T, Count) <= padded_list_limit;

// An enumeration that enum_from can decode: it has at least one enumerator.
template <class E>
concept Enumerated = std::is_enum_v<E> && detail::has_enumerators(^^E);

// An Enumerated E with the mark open_values of foundation/ByteSeal.h: each
// value of its underlying type is a value of E, also a value that names no
// enumerator.
template <class E>
concept OpenEnumeration = Enumerated<E> && detail::is_open_enumeration_at(^^E);

// An Enumerated E with no mark open_values: a value that names no
// enumerator is no value of E.
template <class E>
concept ClosedEnumeration = Enumerated<E> && !detail::is_open_enumeration_at(^^E);

// A type To that decode can make from the bits of a From.  The two have one
// size, they are trivially copyable, and each is plain: the walk of
// detail::is_plain_at accepts it.  Each bit of From is a value bit, so no
// padding bit of the source becomes a value bit of To.  An array of bytes,
// a float and a double have this property.  To is not an array and not
// cv-qualified, because a function cannot return such a type.  Neither type
// holds a cell that threads write, because the copy reads with plain accesses.
template <class To, class From>
concept DecodableFrom = std::is_object_v<To> && !std::is_array_v<To> && std::same_as<To, std::remove_cv_t<To>>
                     && std::is_trivially_copyable_v<To> && std::is_trivially_copyable_v<From>
                     && sizeof(To) == sizeof(From) && detail::is_plain_at(^^To) && detail::is_plain_at(^^From)
                     && detail::has_no_padding_bit_at(^^From) && (!HoldsSharedCell<To>) && (!HoldsSharedCell<From>);

// A word that a copy would make from a run of narrower elements, such as a std::uint64_t from
// eight bytes.  Code often fills such a run in parts, and the read of the word then waits until
// each part is in the cache (the reason of foundation/core/ByteWord.h).  The type does not tell
// who filled the run, so bit_cast and decode refuse each such pair, and read_word reads the
// bytes in registers.
template <class To, class From>
concept WordFromNarrowRun = std::is_scalar_v<To> && (sizeof(To) > 1) && std::is_object_v<From>
                         && detail::run_element_bytes_(^^From) != 0 && detail::run_element_bytes_(^^From) < sizeof(To);

#define CRUCIBLE_NARROW_RUN_REFUSAL                                                                                                          \
    "a word does not come from a run of narrower elements, because the read waits for each store that filled the "                           \
    "run: call read_word<ByteOrder::little>(run.view()) of foundation/core/ByteWord.h for bytes of this host, a "                            \
    "file or a cache, or read_word<ByteOrder::big> for bytes of a network.  Give that word to bit_cast for a "                               \
    "float and to enum_from for an enumeration.  A run whose count only the run time knows gives a run of N bytes with window<N>(offset).  " \
    "Join two wider elements with a shift"

// A type of which each bit pattern of its bytes is a value: plain, with no
// bool, no enumeration over bool, no closed enumeration and no part that
// declares a niche.  An
// integer, a float, an enumeration with no enumerator such as std::byte, an
// open enumeration with no niche, and a class or an array of such parts are
// bit valid.
template <class T>
concept BitValid = std::is_object_v<T> && detail::is_plain_at(^^T) && !detail::has_checked_leaf_at(^^T);

// The enumerator of a closed E whose value is raw, or no value when no
// enumerator of E has the value raw.
template <ClosedEnumeration E>
[[nodiscard]] constexpr Option<E> enum_from(std::underlying_type_t<E> raw) noexcept {
    if (!detail::names_enumerator<E>(raw)) return none;
    return Option<E>::some(static_cast<E>(raw));
}

// The value of an open E whose number is raw.  Each value of the underlying
// type is a value of E, so the door is total: it has no check, no failure
// and no Option.
template <OpenEnumeration E>
[[nodiscard]] constexpr E enum_from(std::underlying_type_t<E> raw) noexcept {
    return static_cast<E>(raw);
}

// The enumerator of E at index in the ascending order of the values of the
// enumerators, each value one time, or no value for an index past the last
// value.  A draw of an index below the count of the values picks each value
// with the same chance.  Constant time.
template <Enumerated E>
[[nodiscard]] constexpr Option<E> enum_at(std::size_t index) noexcept {
    if (index >= detail::enumerator_set<E>.count) return none;
    return Option<E>::some(static_cast<E>(detail::enumerator_set<E>.sorted[index]));
}

// An enumeration E whose values fill a field of Width bits: each value of
// Width bits is the value of an enumerator, such as the four phases of a
// training step in a field of two bits.  An open E fills each field that
// its underlying type holds.  E has no underlying type bool.
template <class E, std::size_t Width>
concept FullField =
    Enumerated<E> && !std::same_as<std::underlying_type_t<E>, bool> && detail::is_full_field<E, Width>();

// The value of E that the low Width bits of word give.  Each value of the
// field is a value of E (FullField), so the read is total: it has no check
// and no failure, and it costs one mask, which folds with a mask of the
// caller.  The bits of word above the field do not count.
template <class E, std::size_t Width, std::integral Word>
    requires FullField<E, Width> && (!std::same_as<Word, bool>)
[[nodiscard]] constexpr E enum_from_field(Word word) noexcept {
    using Unsigned = std::make_unsigned_t<Word>;
    constexpr Unsigned mask = static_cast<Unsigned>((std::uint64_t{1} << Width) - 1);
    return static_cast<E>(static_cast<Unsigned>(word) & mask);
}

// A To with the bits of source, or no value when a bool of To would hold a
// byte other than 0 or 1, a closed enumeration of To would hold a value that
// names no enumerator, or a part of To that declares a niche would hold its
// empty value.  An open enumeration takes each value.  The check of each
// bool and each closed enumeration reads the bytes before a To exists.
// Linear in the number of checked leaves of To.
template <class To, class From>
    requires DecodableFrom<To, From> && (!WordFromNarrowRun<To, From>)
[[nodiscard]] constexpr Option<To> decode(From const& source) noexcept {
    auto const image = __builtin_bit_cast(detail::ByteImage<sizeof(To)>, source);
    if constexpr (detail::has_checked_leaf_at(^^To)) {
        if (!detail::holds_leaf_values_of<To>(image, 0)) return none;
    }
    // Each leaf holds a value, so the copy makes a To.  The test of the niche
    // of To reads the value that Option::some gets, so the compiler removes
    // the test in some().
    To const value = __builtin_bit_cast(To, image);
    if constexpr (detail::declares_niche_at(^^To)) {
        if (detail::NicheRead<To>::holds_empty(value)) return none;
    }
    return Option<To>::some(value);
}

// A To with the bits of source.  Each bit pattern is a value of a bit valid
// To, so the copy has no check and no failure.
template <class To, class From>
    requires BitValid<To> && DecodableFrom<To, From> && (!WordFromNarrowRun<To, From>)
[[nodiscard]] constexpr To bit_cast(From const& source) noexcept {
    return __builtin_bit_cast(To, source);
}

// The bits of a cell that threads write bind to these two overloads, so the
// refusal gives its reason (HoldsSharedCell of foundation/core/ByteFacts.h).
// Each one asks the accepted case first, as the twin of bytes of
// foundation/core/Algorithms.h does.
template <class To, class From>
    requires(!DecodableFrom<To, From>) && (HoldsSharedCell<To> || HoldsSharedCell<From>)
void decode(From const& source) = delete(CRUCIBLE_SHARED_CELL_REFUSAL);

template <class To, class From>
    requires(!DecodableFrom<To, From>) && (HoldsSharedCell<To> || HoldsSharedCell<From>)
void bit_cast(From const& source) = delete(CRUCIBLE_SHARED_CELL_REFUSAL);

template <class To, class From>
    requires DecodableFrom<To, From> && WordFromNarrowRun<To, From>
void decode(From const& source) = delete(CRUCIBLE_NARROW_RUN_REFUSAL);

template <class To, class From>
    requires DecodableFrom<To, From> && WordFromNarrowRun<To, From>
void bit_cast(From const& source) = delete(CRUCIBLE_NARROW_RUN_REFUSAL);

// A class whose fields for_each_field gives, and whose bases for_each_base
// gives: each field of the class and of its bases is public, or the class is
// trivially copyable and plain.  The bytes of a plain class are its value,
// and bit_cast and decode read them already, so the walk shows no state that
// the base hides.  A class with a private address, a private seal or a
// private tag of a sum is refused.  So the walk gives no raw address of a
// Ref, a View or a Box, and no private value of a sealed wrapper.  A class
// that the walk cannot read, such as a class that the unit only declares or a
// class whose state reflection does not show, is refused (fail closed).  The
// plain walk comes before the trait, because the trait needs a complete class.
template <class T>
concept FieldWalkable =
    std::is_class_v<T>
    && (detail::has_only_public_state(^^T) || (detail::is_plain_at(^^T) && std::is_trivially_copyable_v<T>));

// Calls visit(field) for each non-static data member of object, in the order
// of the declarations.  A private member of a plain class is a field too.
// visit gets each field as a const lvalue.  A member of a base class is no
// member of object, so the walk does not visit it.  A class with no member
// gives no call.  visit holds no linear value by value (HoldsNoLinearValue
// of foundation/Linear.h): the walk calls it and ends it, and a call is no
// consume.  visit stores no borrow outside the walk and keeps none for its next
// call (StoresNoBorrowOutside of foundation/core/CaptureStore.h, for the type
// field_visit_t).  Complexity: one call of visit for each member.
template <class T, class Visit>
    requires FieldWalkable<T> && ::foundation::linear::HoldsNoLinearValue<Visit>
          && StoresNoBorrowOutside<detail::field_visit_t<T, Visit>&>
constexpr void for_each_field(T const& object, Visit&& visit) noexcept {
    detail::field_visit_t<T, Visit>& take_field = visit;
    detail::visit_fields_(object, take_field, std::make_index_sequence<detail::member_count(^^T)>{});
}

// A visit that holds a linear value by value binds to this overload, and to
// the same twin of for_each_base, so the refusal gives its reason.
template <class T, class Visit>
    requires FieldWalkable<T> && (!::foundation::linear::HoldsNoLinearValue<Visit>)
void for_each_field(T const& object, Visit&& visit) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A visit that can store a borrow of a field outside the walk binds to this
// overload, and to the same twin of for_each_base, so the refusal gives its
// reason.
template <class T, class Visit>
    requires FieldWalkable<T> && ::foundation::linear::HoldsNoLinearValue<Visit>
              && (!StoresNoBorrowOutside<detail::field_visit_t<T, Visit>&>)
void for_each_field(T const& object, Visit&& visit) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// Calls visit(base) for each direct base subobject of object, in the order
// of the declarations.  A private base is a base too.  visit gets each base
// as a const lvalue of the base type, so a walk of the base reads its own
// bases and fields.  A class with no base gives no call.  A walk of the
// whole state of a class visits its bases first and then its fields, as the
// constructor of the class makes them.  Complexity: one call of visit for
// each direct base.
template <class T, class Visit>
    requires FieldWalkable<T> && ::foundation::linear::HoldsNoLinearValue<Visit>
          && StoresNoBorrowOutside<detail::base_visit_t<T, Visit>&>
constexpr void for_each_base(T const& object, Visit&& visit) noexcept {
    detail::base_visit_t<T, Visit>& take_base = visit;
    detail::visit_bases_(object, take_base, std::make_index_sequence<detail::base_count(^^T)>{});
}

template <class T, class Visit>
    requires FieldWalkable<T> && (!::foundation::linear::HoldsNoLinearValue<Visit>)
void for_each_base(T const& object, Visit&& visit) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

template <class T, class Visit>
    requires FieldWalkable<T> && ::foundation::linear::HoldsNoLinearValue<Visit>
              && (!StoresNoBorrowOutside<detail::base_visit_t<T, Visit>&>)
void for_each_base(T const& object, Visit&& visit) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

}  // namespace foundation::core
