#pragma once

// What a type states about the bit patterns that are no value of it.
//
//   has_enumerators(type)            an enumeration with at least one enumerator
//   is_open_enumeration_at(type)     each value of the underlying type is a value
//   is_closed_enumeration_at(type)   only the enumerators are values
//   NamesMemberNiche<T>              a class that declares a member of the niche
//                                    protocol of foundation/core/Choice.h
//
// These four questions read the definition of the type and no other class.  So
// they stand below foundation/core/Choice.h and foundation/core/Scalar.h, and
// the record of the bytes of a type (foundation/core/ByteFacts.h) reads them
// too.

#include <foundation/ByteSeal.h>

#include <meta>

namespace foundation::core::detail {

// True for an enumeration with at least one enumerator.
[[nodiscard]] consteval bool has_enumerators(std::meta::info type) {
    return std::meta::is_enum_type(type) && !std::meta::enumerators_of(type).empty();
}

// True for an enumeration with the mark open_values of foundation/ByteSeal.h:
// each value of its underlying type is a value of it.
[[nodiscard]] consteval bool is_open_enumeration_at(std::meta::info spelled) {
    std::meta::info const type = std::meta::remove_cv(std::meta::dealias(spelled));
    return std::meta::is_enum_type(type)
        && !std::meta::annotations_of_with_type(type, ^^::foundation::core::open_values).empty();
}

// True for an enumeration with at least one enumerator and no mark
// open_values: a value that names no enumerator is no value of it.
[[nodiscard]] consteval bool is_closed_enumeration_at(std::meta::info spelled) {
    std::meta::info const type = std::meta::remove_cv(std::meta::dealias(spelled));
    return has_enumerators(type) && !is_open_enumeration_at(type);
}

// True for an enumeration over bool.  A byte other than 0 or 1 is no value of it,
// also when it has no enumerator or states open_values.
[[nodiscard]] consteval bool is_enumeration_over_bool_at(std::meta::info spelled) {
    std::meta::info const type = std::meta::remove_cv(std::meta::dealias(spelled));
    return std::meta::is_enum_type(type) && std::meta::dealias(std::meta::underlying_type(type)) == ^^bool;
}

// True for an enumeration of which some bytes are no value: a closed one, and each
// one over bool.
[[nodiscard]] consteval bool is_checked_enumeration_at(std::meta::info spelled) {
    return is_closed_enumeration_at(spelled) || is_enumeration_over_bool_at(spelled);
}

// True when the member that the reflection names is a member of the class
// itself, and not of a base class.  The caller names the member only when
// the class has one public member of that name.  The test reads no list of
// the members of the class, so a member function of the class whose return
// type is deduced later, such as a function that names an Option of the
// class, stays open.
consteval bool is_own_member(std::meta::info member, std::meta::info type) {
    return std::meta::parent_of(member) == std::meta::dealias(type);
}

// The own public members of the niche protocol that a class declares.
template <class T>
consteval bool declares_own_niche_empty() {
    if constexpr (requires { &T::niche_empty; }) {
        return is_own_member(^^T::niche_empty, ^^T);
    } else {
        return false;
    }
}

template <class T>
consteval bool declares_own_niche_test() {
    if constexpr (requires { &T::is_niche_empty; }) {
        return is_own_member(^^T::is_niche_empty, ^^T);
    } else {
        return false;
    }
}

template <class T>
consteval bool declares_own_niche_statement() {
    if constexpr (requires { &T::is_niche_empty_never_built; }) {
        return is_own_member(^^T::is_niche_empty_never_built, ^^T);
    } else {
        return false;
    }
}

// A class that declares a member of the member protocol, also only the
// statement is_niche_empty_never_built, so a statement with no member pair
// declares a niche that is not well formed, and the payload gate refuses it.
template <class T>
concept NamesMemberNiche =
    declares_own_niche_empty<T>() || declares_own_niche_test<T>() || declares_own_niche_statement<T>();

}  // namespace foundation::core::detail
