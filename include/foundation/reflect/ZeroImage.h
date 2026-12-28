#pragma once

// The zero image of a record: the value-initialized object of a class holds
// zero in each scalar subobject, so fresh zero pages hold that object, and a
// record that lives at its place starts in them with no write.
//
//   ZeroImage<T>     a class whose T{} reads zero in each scalar subobject,
//                    at each depth: each base, each member, each element of
//                    an array, also a private member and the word inside a
//                    std::atomic.  A float or a double reads zero only as
//                    +0.  A union, a reference member, a pointer to a member
//                    and a long double fail, because a zero byte names no
//                    value of them on each platform.  A null pointer to a data
//                    member has no zero byte
//
// The walk value-initializes T in constant evaluation and reads each scalar
// through a splice of the parts that record_parts_ of
// foundation/reflect/NamedBytes.h gives, so it needs no friend of T and no
// copy of T.  The class of a record that deletes its copy, or that holds an
// atomic, takes it: such a class is no type of ValueInitIsZeroBytes of
// foundation/Lifetime.h, whose bit cast copies the object.  A padding byte is
// no part of the value: zero pages hold zero there too.  Complexity: O(bytes
// of T) at compile time.

#include <foundation/reflect/NamedBytes.h>

#include <meta>
#include <type_traits>

namespace foundation::reflect {

namespace detail {

template <class T>
[[nodiscard]] consteval bool reads_zero_(T const& object) {
    if constexpr (std::is_same_v<T, float>) {
        return __builtin_bit_cast(unsigned int, object) == 0U;
    } else if constexpr (std::is_same_v<T, double>) {
        return __builtin_bit_cast(unsigned long, object) == 0UL;
    } else if constexpr (std::is_floating_point_v<T> || std::is_union_v<T> || std::is_member_pointer_v<T>) {
        return false;
    } else if constexpr (std::is_scalar_v<T>) {
        return object == T{};
    } else if constexpr (std::is_array_v<T>) {
        for (auto const& element : object) {
            if (!::foundation::reflect::detail::reads_zero_(element)) return false;
        }
        return true;
    } else {
        bool reads = true;
        template for (constexpr std::meta::info base :
                      ::foundation::reflect::detail::record_parts_<^^T>(RecordPart::bases)) {
            reads = reads && ::foundation::reflect::detail::reads_zero_(object.[:base:]);
        }
        template for (constexpr std::meta::info member :
                      ::foundation::reflect::detail::record_parts_<^^T>(RecordPart::members)) {
            if constexpr (std::meta::is_reference_type(std::meta::type_of(member))) {
                reads = false;
            } else {
                reads = reads && ::foundation::reflect::detail::reads_zero_(object.[:member:]);
            }
        }
        return reads;
    }
}

template <class T>
[[nodiscard]] consteval bool value_init_reads_zero_() {
    T const object{};
    return ::foundation::reflect::detail::reads_zero_(object);
}

}  // namespace detail

// A class whose value-initialized object holds zero in each scalar
// subobject (the zero image).
template <class T>
concept ZeroImage = std::is_class_v<T> && (!std::is_union_v<T>) && std::is_default_constructible_v<T> && requires {
    typename std::bool_constant<detail::value_init_reads_zero_<T>()>;
} && detail::value_init_reads_zero_<T>();

}  // namespace foundation::reflect
