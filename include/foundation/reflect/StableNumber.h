#pragma once

// The declared number of an identity that leaves the process.
//
// An identity that a hash folds, a file holds or a wire carries must not move
// when its type, tag or label is renamed or moved to another namespace.  The
// number of the identity is declared beside it, and each reader of the
// identity reads the number and never the name:
//
//   struct [[=::foundation::reflect::stable_number{7}]] Shrink {};
//
// A number is below 2^63, and an entity declares one number at most.  The
// reader of a family states where the numbers of the family must be distinct,
// such as the labels of one choice of a session protocol
// (fixy/session/Fold.h).

#include <foundation/reflect/Annotation.h>

#include <cstddef>
#include <cstdint>
#include <meta>

namespace foundation::reflect {

struct stable_number {
    std::uint64_t value = 0;
};

// The bound of a declared number: each number is below it.
inline constexpr std::uint64_t stable_number_bound = std::uint64_t{1} << 63;

// The numbers that an entity declares: their count, and the first.
struct declared_stable_number {
    std::size_t count = 0;
    std::uint64_t value = 0;
};

// The stable_number annotations of an entity.  An entity that is no complete
// class or enumeration and no function declares none.  Complexity: linear in
// the annotations of the entity.
[[nodiscard]] consteval declared_stable_number declared_stable_number_of(std::meta::info entity) {
    // A type query throws on a reflection of a function, so the function
    // goes first.
    const bool can_annotate = std::meta::is_function(entity)
                           || ((std::meta::is_class_type(entity) || std::meta::is_enum_type(entity))
                               && std::meta::is_complete_type(entity));
    if (!can_annotate) return {};
    const TypedAnnotations found = typed_annotations_of(entity, ^^stable_number);
    if (found.count == 0) return {};
    return {found.count, std::meta::extract<stable_number>(found.first).value};
}

// True when the entity declares one number below the bound.
[[nodiscard]] consteval bool is_valid_stable_number(declared_stable_number declared) {
    return declared.count == 1 && declared.value < stable_number_bound;
}

}  // namespace foundation::reflect
