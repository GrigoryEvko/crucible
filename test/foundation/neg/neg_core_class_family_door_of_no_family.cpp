// A base class that states no class family has no door to a derived class:
// try_member refuses it, so a reference of the base gives no object of the
// derived class through the base.

#include <foundation/ByteSeal.h>
#include <foundation/core/ClassFamily.h>

#include <cstdint>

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

[[maybe_unused]] void open_derived(Plain& plain) { static_cast<void>(::foundation::core::try_member<Derived>(plain)); }

}  // namespace

int main() {}
