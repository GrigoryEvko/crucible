// A class outside the base brings the statement of a base class into its own
// scope with a using-declaration.  The statement is no member that the class
// declares, and the niche protocol reads only the own members of a class
// (the niche protocol of foundation/core/Choice.h).  So the class states
// nothing, the storage of a full Option tests the payload, and the frame
// door with_mut, which needs the statement, does not compile.

#include <foundation/core/Choice.h>

#include <cstdint>

struct StatedBase {
    static constexpr ::foundation::core::niche_statement is_niche_empty_never_built{};
};

class UsingSlot : public StatedBase {
    std::uint32_t raw_ = 0;
    constexpr explicit UsingSlot(std::uint32_t raw) noexcept : raw_{raw} {}

public:
    using StatedBase::is_niche_empty_never_built;

    [[nodiscard]] static constexpr UsingSlot first(::foundation::core::niche_key<UsingSlot> const&) noexcept {
        return UsingSlot{1u};
    }
    [[nodiscard]] static constexpr UsingSlot niche_empty(::foundation::core::niche_key<UsingSlot> const&) noexcept {
        return UsingSlot{0u};
    }
    [[nodiscard]] constexpr bool is_niche_empty(::foundation::core::niche_key<UsingSlot> const&) const noexcept {
        return raw_ == 0;
    }
};

int main() {
    ::foundation::core::Option<UsingSlot> slot{};
    slot.with_mut([](auto) noexcept {}, [] noexcept {});
    return 0;
}
