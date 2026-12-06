// A class outside the base takes the statement of a base class by
// inheritance, so its own definition states nothing.  The niche protocol
// reads only the own members of a class (the niche protocol of
// foundation/core/Choice.h), so the storage of a full Option tests the
// payload, and the frame door with_mut, which needs the statement, does not
// compile.

#include <foundation/core/Choice.h>

#include <cstdint>

struct StatedBase {
    static constexpr ::foundation::core::niche_statement is_niche_empty_never_built{};
};

class InheritedSlot : public StatedBase {
    std::uint32_t raw_ = 0;
    constexpr explicit InheritedSlot(std::uint32_t raw) noexcept : raw_{raw} {}

public:
    [[nodiscard]] static constexpr InheritedSlot first(::foundation::core::niche_key<InheritedSlot> const&) noexcept {
        return InheritedSlot{1u};
    }
    [[nodiscard]] static constexpr InheritedSlot
    niche_empty(::foundation::core::niche_key<InheritedSlot> const&) noexcept {
        return InheritedSlot{0u};
    }
    [[nodiscard]] constexpr bool is_niche_empty(::foundation::core::niche_key<InheritedSlot> const&) const noexcept {
        return raw_ == 0;
    }
};

int main() {
    ::foundation::core::Option<InheritedSlot> slot{};
    slot.with_mut([](auto) noexcept {}, [] noexcept {});
    return 0;
}
