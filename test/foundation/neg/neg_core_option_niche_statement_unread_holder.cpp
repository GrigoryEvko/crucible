// A class outside the base states that no door builds its empty value.  A
// public static door gives a class that holds only an unnamed bit-field.  That
// class is not empty, and reflection shows no base and no member of it, so the
// walk of the doors cannot tell if the door gives a value that holds the slot
// (holds_class, the check of the statement of foundation/core/Choice.h).  The
// walk gives no answer for such a class: it stops the build and names the
// class.

#include <foundation/core/Choice.h>

#include <cstdint>

namespace unshown_holder {

struct Unshown {
    unsigned : 8;
};

}  // namespace unshown_holder

class UnshownDoorSlot {
    std::uint32_t raw_ = 0;
    constexpr explicit UnshownDoorSlot(std::uint32_t raw) noexcept : raw_{raw} {}

public:
    constexpr UnshownDoorSlot(UnshownDoorSlot const&) noexcept = default;
    [[nodiscard]] static constexpr UnshownDoorSlot of(std::uint32_t raw,
                                                      ::foundation::core::niche_key<UnshownDoorSlot> const&) noexcept {
        return UnshownDoorSlot{raw};
    }
    [[nodiscard]] static constexpr unshown_holder::Unshown shape() noexcept { return unshown_holder::Unshown{}; }

    static constexpr ::foundation::core::niche_statement is_niche_empty_never_built{};
    [[nodiscard]] static constexpr UnshownDoorSlot
    niche_empty(::foundation::core::niche_key<UnshownDoorSlot> const&) noexcept {
        return UnshownDoorSlot{0xFFFFFFFFu};
    }
    [[nodiscard]] constexpr bool is_niche_empty(::foundation::core::niche_key<UnshownDoorSlot> const&) const noexcept {
        return raw_ == 0xFFFFFFFFu;
    }
};

int main() { return ::foundation::core::Option<UnshownDoorSlot>{}.is_some() ? 1 : 0; }
