#pragma once

// A class family for the fixtures whose body borrows the base of a family (rule 9 of
// foundation/Transfer.h).  The base holds only const members, so its own parts pass each
// gate.  One member class holds a cell on which a body can wait, and the other one holds a
// plain int that a const object lets a body write.

#include <fixy/Core.h>
#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/core/ClassFamily.h>
#include <foundation/core/Ref.h>

#include <cstdint>
#include <utility>

namespace class_family_rig {

namespace core = ::foundation::core;

struct[[= ::foundation::brand::arena_family_brand{}]] Shapes final {};

enum class ShapeKind : std::uint8_t {
    leaf,
    member,
};

// The base of a family of one member class.
template <class Member>
struct[[= core::family_base{}]] Shape {
    using brand_type = Shapes;

    explicit Shape(core::ArenaBuildKey<Shapes, Shape> key) noexcept : kind{core::mint_family_role<Shape>(key).tag()} {}
    Shape(core::FamilyRole<Shape> role, core::ArenaBuildKey<Shapes, Shape> /*key*/) noexcept : kind{role.tag()} {}
    Shape(Shape const&) = delete("a shape stays in its arena");
    Shape(Shape&&) = delete("a shape stays in its arena");

    ShapeKind const kind{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    using class_family =
        core::ClassFamily<&Shape::kind, ShapeKind::leaf, core::family_member<ShapeKind::member, Member>>;
};

struct Flagged : Shape<Flagged> {
    explicit Flagged(core::ArenaBuildKey<Shapes, Flagged> key) noexcept
        : Shape{core::mint_family_role<Shape<Flagged>>(key), std::move(key).for_base<Shape<Flagged>>()} {}
    mutable ::fixy::Atomic<int> started{0};
};

struct Cached : Shape<Cached> {
    explicit Cached(core::ArenaBuildKey<Shapes, Cached> key) noexcept
        : Shape{core::mint_family_role<Shape<Cached>>(key), std::move(key).for_base<Shape<Cached>>()} {}
    mutable int reads = 0;
};

}  // namespace class_family_rig
