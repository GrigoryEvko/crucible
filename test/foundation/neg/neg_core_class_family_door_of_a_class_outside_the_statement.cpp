// A class that derives from the base of a family, and that no row of the
// statement names, is no member of the family: expect_member refuses it, so
// no tag of the family gives an object of that class.

#include <foundation/ByteSeal.h>
#include <foundation/core/ClassFamily.h>

#include <cstdint>
#include <utility>

namespace {

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};

enum class Kind : std::uint8_t {
    leaf,
    sum,
};

struct Sum;

struct[[= ::foundation::core::family_base{}]] Shape {
    using brand_type = Family;
    explicit constexpr Shape(::foundation::core::ArenaBuildKey<Family, Shape> key) noexcept
        : kind{::foundation::core::mint_family_role<Shape>(key).tag()} {}
    constexpr Shape(::foundation::core::FamilyRole<Shape> role,
                    ::foundation::core::ArenaBuildKey<Family, Shape> /*key*/) noexcept
        : kind{role.tag()} {}
    Shape(Shape const&) = delete("a shape stays in its arena");
    Shape(Shape&&) = delete("a shape stays in its arena");
    Kind kind{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    using class_family =
        ::foundation::core::ClassFamily<&Shape::kind, Kind::leaf, ::foundation::core::family_member<Kind::sum, Sum>>;
};

struct Sum : Shape {
    explicit constexpr Sum(::foundation::core::ArenaBuildKey<Family, Sum> key) noexcept
        : Shape{::foundation::core::mint_family_role<Shape>(key), std::move(key).for_base<Shape>()} {}
    int value = 0;
};

// A sibling of Sum that the statement does not name.
struct Stray : Shape {
    int extra = 0;
};

[[maybe_unused]] void open_stray(Shape& shape) { static_cast<void>(::foundation::core::expect_member<Stray>(shape)); }

}  // namespace

int main() {}
