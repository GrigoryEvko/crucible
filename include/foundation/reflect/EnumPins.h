// SPDX-License-Identifier: Apache-2.0
//
// A pin table fixes the underlying value of each enumerator of one enum,
// and pin_enum compares the table with the enum by reflection.
//
// An enum is pinned when its values are part of a format: a cache key
// folds them, or a stored or transmitted record carries them.  A new
// enumerator then takes the next free value and extends its table in the
// same change, and a renumber fails the build until the table moves with
// it, which makes the renumber a visible format migration.
//
// The table is written by hand and never derived from the enum, because a
// derived table agrees with every renumber and pins nothing.
//
// pin_enum pins the value and the spelling of each enumerator, for an enum
// whose names are a format too.  pin_enum_values pins the value alone, so a
// rename of an enumerator moves no pin.

#pragma once

#include <foundation/reflect/EnumName.h>
#include <foundation/reflect/ReflectionList.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace foundation::reflect {

// One expected enumerator: the identifier as it is written, and the value
// the format pins it to.  The identifier is a string literal.  The value has
// the underlying type of E, so a value that E cannot hold is a narrowing error
// in the table itself.  Each row gives the two fields, so each field is const,
// and a row that leaves one out is an error.
template <ScopedEnum E>
struct enum_pin {
    char const* const name;
    std::underlying_type_t<E> const value;
};

// True when the enumerators of E are exactly the entries of `expected`.
// The table deduces E, so a table cannot be checked against another enum.
//
// The walk runs over the enum and looks each enumerator up by identifier,
// so a renamed enumerator and a moved value are both caught.  The size
// comparison catches the other direction, an entry that no enumerator
// answers to, which the walk alone cannot see.  The distinctness pass
// catches a table that names one enumerator twice, which would leave a
// second entry unread while the sizes still agreed.
//
// The table and the enum hold at most a few dozen entries, so the
// quadratic passes cost nothing at compile time.
template <ScopedEnum E, std::size_t N>
[[nodiscard]] consteval bool pin_enum(std::array<enum_pin<E>, N> const& expected) noexcept {
    using Underlying = std::underlying_type_t<E>;
    // The call names its namespace, so argument-dependent lookup adds no
    // overload of another file.
    static constexpr ReflectionList enumerators =
        ::foundation::reflect::reflection_list(std::meta::enumerators_of(^^E));
    if (enumerators.size() != N) return false;

    for (std::size_t i = 0; i < N; ++i) {
        for (std::size_t j = i + 1; j < N; ++j) {
            if (is_same_literal(expected[i].name, expected[j].name)) return false;
        }
    }

    bool pinned = true;
// An expansion statement unrolls into successive scopes that each
// declare the same induction variable, so -Wshadow fires once per
// iteration.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto en : enumerators) {
        constexpr auto value = static_cast<Underlying>([:en:]);
        bool matched = false;
        for (const enum_pin<E>& pin : expected) {
            if (is_named(en, pin.name)) {
                matched = pin.value == value;
                break;
            }
        }
        pinned = pinned && matched;
    }
#pragma GCC diagnostic pop
    return pinned;
}

// One expected enumerator of a value pin: the enumerator itself, and the
// value the format pins it to.  The table names the enumerator through the
// language, so a rename moves the spelling of the table with the enum and
// moves no value.
template <ScopedEnum E>
struct enum_value_pin {
    E const enumerator;
    std::underlying_type_t<E> const value;
};

// True when the enumerators of E are exactly the entries of `expected`, by
// value and not by name.  A value pin suits an enum whose values are a
// format and whose spellings are not: a hashed, stored or transmitted kind.
// A rename keeps the pin, and a renumber, an enumerator in the middle and a
// missing entry each fail it.
//
// The walk over the enum finds each enumerator in the table, and the size
// comparison and the distinctness pass close the other direction, as in
// pin_enum.  Two enumerators of one value cannot be told apart by value,
// so an enum with such an alias does not take a value pin.
//
// The table is any range of enum_value_pin<E> that a range-for reads, such
// as a FixedArray of the base, so a caller outside the base names no std
// container.
//
// Complexity: quadratic in the count of the enumerators, at compile time.
template <class Table>
[[nodiscard]] consteval bool pin_enum_values(Table const& expected) noexcept {
    using Pin = std::remove_cvref_t<decltype(*expected.begin())>;
    using E = std::remove_const_t<decltype(Pin::enumerator)>;
    static_assert(std::is_same_v<Pin, enum_value_pin<E>>, "a value pin table holds enum_value_pin entries");
    using Underlying = std::underlying_type_t<E>;
    static constexpr ReflectionList enumerators =
        ::foundation::reflect::reflection_list(std::meta::enumerators_of(^^E));

    std::size_t count = 0;
    for (const Pin& pin : expected) {
        if (static_cast<Underlying>(pin.enumerator) != pin.value) return false;
        std::size_t equal = 0;
        for (const Pin& other : expected) {
            if (other.enumerator == pin.enumerator) ++equal;
        }
        if (equal != 1) return false;
        ++count;
    }
    if (enumerators.size() != count) return false;

    bool pinned = true;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto en : enumerators) {
        constexpr auto value = static_cast<Underlying>([:en:]);
        bool matched = false;
        for (const Pin& pin : expected) {
            matched = matched || pin.value == value;
        }
        pinned = pinned && matched;
    }
#pragma GCC diagnostic pop
    return pinned;
}

}  // namespace foundation::reflect
