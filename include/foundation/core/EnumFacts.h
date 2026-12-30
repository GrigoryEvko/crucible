#pragma once

// The facts that an enumeration states at its enumerators, each one as an
// annotation of one class.
//
//   enum Counter : std::uint32_t {
//       BYTES_READ [[= CounterFact{Group::file_io, Kind::amount}]] = 0,
//   };
//
//   enumerator_fact<E, Fact>(value, fallback)   the annotation of the type Fact
//       on the first enumerator of E with the value value, or fallback
//   count_enumerators_without<E, Fact>()        the enumerators of E that do not
//       carry exactly one annotation of the type Fact
//   enumerator_text_of<E>(value)                the identifier of the first
//       enumerator of E with the value value, or no text
//
// E can be an unscoped enumeration too.  Each function runs in constant
// evaluation alone, so no integer of the run time passes for an enumerator.
// enumerator_name_text of foundation/core/Text.h names a value of a scoped
// enumeration at run time.
//
// The fact stands beside the name and the number that it belongs to, so no
// second list can miss an enumerator or name a wrong one.  The check file of
// the header with the enumeration holds the count to the enumerators that
// need no fact.

#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/EnumName.h>

#include <cstddef>
#include <cstdint>
#include <meta>

namespace foundation::core {

// Complexity: linear in the enumerators and in their annotations.
template <class E, class Fact>
[[nodiscard]] consteval Fact enumerator_fact(std::uint64_t value, Fact fallback) {
    for (const std::meta::info enumerator : std::meta::enumerators_of(^^E)) {
        if (static_cast<std::uint64_t>(std::meta::extract<E>(enumerator)) != value) continue;
        const ::foundation::reflect::TypedAnnotations facts =
            ::foundation::reflect::typed_annotations_of(enumerator, ^^Fact);
        return facts.count == 1 ? std::meta::extract<Fact>(facts.first) : fallback;
    }
    return fallback;
}

// Complexity: linear in the enumerators and in their annotations.
template <class E, class Fact>
[[nodiscard]] consteval std::size_t count_enumerators_without() {
    std::size_t count = 0;
    for (const std::meta::info enumerator : std::meta::enumerators_of(^^E))
        count += ::foundation::reflect::typed_annotations_of(enumerator, ^^Fact).count == 1 ? 0U : 1U;
    return count;
}

// Complexity: linear in the enumerators.
template <class E>
[[nodiscard]] consteval Option<TextView> enumerator_text_of(std::uint64_t value) {
    for (const std::meta::info enumerator : std::meta::enumerators_of(^^E)) {
        if (static_cast<std::uint64_t>(std::meta::extract<E>(enumerator)) != value) continue;
        const ::foundation::reflect::detail::NameChars name =
            ::foundation::reflect::detail::read_identifier_chars(enumerator);
        return Option<TextView>::some(mint_static_text(name.first, name.size));
    }
    return Option<TextView>{none};
}

}  // namespace foundation::core
