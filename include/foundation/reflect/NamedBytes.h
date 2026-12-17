#pragma once

// The byte map of a record: each byte of a class is a byte of one of its
// named members, and each member states its initializer.
//
//   names_each_byte<T>()        true when T is a class with no base and no
//                               bit-field, its first nonstatic data member
//                               starts at offset 0, each member starts where
//                               the member before it ends, and the last one
//                               ends at sizeof(T).  So no byte of T is
//                               padding.  An empty member that shares its
//                               place with another member, such as a seal
//                               of [[no_unique_address]], takes no byte
//   initializes_each_member<T>()
//                               true when each nonstatic data member of T
//                               has a default member initializer
//   NamedBytes<T>               a class that holds both
//
// record_parts_ reads the bases and the members of a class, private ones
// too, through access_context::unchecked: the one read of private state of
// this header and of foundation/reflect/ZeroImage.h.  So a check file of a
// record states the gate with no friend and no member function of the
// record.  The walk reads the offsets, the sizes and the initializers of the
// members of T alone, and no value: a member of a class type answers for its
// own bytes.  Complexity: O(members of T) at compile time.

#include <foundation/reflect/ReflectionList.h>

#include <cstddef>
#include <meta>
#include <type_traits>

namespace foundation::reflect {

namespace detail {

// The two lists of parts of a class.
enum class RecordPart : unsigned char {
    bases,
    members,
};

// The bases or the nonstatic data members of the class Type, private ones
// too, in declaration order, in a list that depends on Type.
template <std::meta::info Type>
[[nodiscard]] consteval ReflectionList record_parts_(RecordPart part) {
    std::meta::access_context const everywhere = std::meta::access_context::unchecked();
    if (part == RecordPart::bases) {
        return ::foundation::reflect::reflection_list<Type>(std::meta::bases_of(Type, everywhere));
    }
    return ::foundation::reflect::reflection_list<Type>(std::meta::nonstatic_data_members_of(Type, everywhere));
}

}  // namespace detail

template <class T>
[[nodiscard]] consteval bool names_each_byte() {
    if (!std::meta::is_class_type(^^T)) return false;
    if (!detail::record_parts_<^^T>(detail::RecordPart::bases).is_empty()) return false;
    std::size_t end = 0;
    for (std::meta::info const member : detail::record_parts_<^^T>(detail::RecordPart::members)) {
        if (std::meta::is_bit_field(member)) return false;
        std::meta::member_offset const place = std::meta::offset_of(member);
        if (place.bits != 0 || place.bytes < 0) return false;
        // The offset is not negative, so its bits are its value as a size.
        std::size_t const at = __builtin_bit_cast(std::size_t, place.bytes);
        std::meta::info const member_type = std::meta::type_of(member);
        bool const is_empty = std::meta::is_class_type(member_type) && std::meta::is_empty_type(member_type);
        if (is_empty && at < end) continue;
        if (at != end) return false;
        end += std::meta::size_of(member_type);
    }
    return end == sizeof(T);
}

template <class T>
[[nodiscard]] consteval bool initializes_each_member() {
    for (std::meta::info const member : detail::record_parts_<^^T>(detail::RecordPart::members)) {
        if (!std::meta::has_default_member_initializer(member)) return false;
    }
    return true;
}

// A class whose each byte is a byte of a named member with an initializer
// (the byte map).
template <class T>
concept NamedBytes = std::is_class_v<T> && (!std::is_union_v<T>) && ::foundation::reflect::names_each_byte<T>()
                  && ::foundation::reflect::initializes_each_member<T>();

}  // namespace foundation::reflect
