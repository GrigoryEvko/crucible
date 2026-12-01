// A statement of a family that a class writes for the tag member of a
// different class states no family: the class of the tag member is not the
// class of the statement.  So a class that wraps a base with no statement
// gives no door to a class that derives from that base.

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

// A base with a tag member and no statement.
struct Plain {
    using brand_type = Family;
    explicit constexpr Plain(::foundation::core::ArenaBuildKey<Family, Plain> /*key*/) noexcept {}
    Plain(Plain const&) = delete("a plain object stays in its arena");
    Plain(Plain&&) = delete("a plain object stays in its arena");
    Kind kind{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A class that states the family of the tag member of Plain.
struct[[= ::foundation::core::family_base{}]] Wrapper : Plain {
    explicit constexpr Wrapper(::foundation::core::ArenaBuildKey<Family, Wrapper> key) noexcept
        : Plain{std::move(key).for_base<Plain>()} {}
    using class_family =
        ::foundation::core::ClassFamily<&Plain::kind, Kind::leaf, ::foundation::core::family_member<Kind::sum, Sum>>;
};

struct Sum : Wrapper {
    explicit constexpr Sum(::foundation::core::ArenaBuildKey<Family, Sum> key) noexcept
        : Wrapper{std::move(key).for_base<Wrapper>()} {}
    int value = 0;
};

[[maybe_unused]] void open_sum(Wrapper& wrapper) { static_cast<void>(::foundation::core::try_member<Sum>(wrapper)); }

}  // namespace

int main() {}
