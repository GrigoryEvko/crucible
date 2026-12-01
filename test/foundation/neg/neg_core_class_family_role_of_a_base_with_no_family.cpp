// A base class that states no class family gives no role: mint_family_role
// refuses it, so no constructor writes a tag of a family that no statement
// names.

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

struct Plain {
    using brand_type = Family;
    explicit constexpr Plain(::foundation::core::ArenaBuildKey<Family, Plain> /*key*/) noexcept {}
    Plain(Plain const&) = delete("a plain object stays in its arena");
    Plain(Plain&&) = delete("a plain object stays in its arena");
    Kind kind{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

struct Derived : Plain {
    explicit constexpr Derived(::foundation::core::ArenaBuildKey<Family, Derived> key) noexcept
        : Plain{std::move(key).for_base<Plain>()} {}
    int value = 0;
};

// The role of a key of Derived in the family of Plain, which states none.
[[maybe_unused]] void take_role(::foundation::core::ArenaBuildKey<Family, Derived> const& key) {
    static_cast<void>(::foundation::core::mint_family_role<Plain>(key));
}

}  // namespace

int main() {}
