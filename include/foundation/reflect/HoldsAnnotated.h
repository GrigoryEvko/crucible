#pragma once

// HoldsAnnotated<T, Annotation>: true when T holds by value a class that
// carries an annotation of the type Annotation.  T holds such a class when it
// is one, or when it has a base or a nonstatic data member of a type that
// holds one, private ones too, or when it is an array of such elements.  A
// pointer and a reference hold no class by value, and an incomplete class
// holds none.  A class cannot hold itself by value, so the walk ends.
//
// The walk reads the parts of a class through record_parts_ of
// foundation/reflect/NamedBytes.h, the one door of the walks that reads each
// member, so it adds no unchecked use of its own.  It names the type of each
// part through a splice, so it lives in this layer, which names any type: a
// part can be a std type, and a language layer of utils/rule-table.txt names
// no such type.  HoldsSecret of foundation/core/Zeroize.h reads it.
//
// Complexity: linear in the parts of the type at each depth, at compile time.

#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/NamedBytes.h>

#include <meta>
#include <type_traits>

namespace foundation::reflect {

namespace detail {

template <class T, std::meta::info Annotation>
[[nodiscard]] consteval bool holds_annotated_() {
    using Plain = std::remove_cv_t<std::remove_all_extents_t<T>>;
    // The class itself and not the alias, whose reflection carries no
    // annotation of the class.
    constexpr std::meta::info type = std::meta::dealias(^^Plain);
    if constexpr (!std::is_class_v<Plain> && !std::is_union_v<Plain>) {
        return false;
    } else if constexpr (!std::meta::is_complete_type(type)) {
        return false;
    } else {
        if (::foundation::reflect::carries_annotation(type, Annotation)) return true;
        bool is_held = false;
        template for (constexpr std::meta::info base :
                      ::foundation::reflect::detail::record_parts_<type>(RecordPart::bases)) {
            is_held =
                is_held
                || ::foundation::reflect::detail::holds_annotated_<typename[:std::meta::type_of(base):], Annotation>();
        }
        template for (constexpr std::meta::info member :
                      ::foundation::reflect::detail::record_parts_<type>(RecordPart::members)) {
            is_held =
                is_held
                || ::foundation::reflect::detail::holds_annotated_<typename[:std::meta::type_of(member):],
                                                                                                         Annotation>();
        }
        return is_held;
    }
}

}  // namespace detail

// True when T holds by value a class that carries an annotation of the type
// Annotation (the header comment).
template <class T, class Annotation>
concept HoldsAnnotated = ::foundation::reflect::detail::holds_annotated_<T, ^^Annotation>();

}  // namespace foundation::reflect
