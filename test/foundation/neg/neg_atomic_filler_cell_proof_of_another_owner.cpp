// Negative-compile test. This file must fail to compile.
//
// The cell of one filler names its filler in its type (the cell of one
// filler in foundation/core/Atomic.h).  The owner of another class makes a
// proof of the same role, but the proof names that class, so the fill of the
// cell has no overload for it.
//
// Expected diagnostic: no fill of the cell takes the proof of the other
// owner.

#include <foundation/SoleWriterProof.h>
#include <foundation/core/Atomic.h>

#include <cstdint>

namespace {

struct Role final {};

struct Slot {
    std::uint32_t raw = 0;
    [[nodiscard]] static constexpr Slot niche_empty(::foundation::core::niche_key<Slot> const&) noexcept {
        return Slot{0xFFFFFFFFu};
    }
    [[nodiscard]] constexpr bool is_niche_empty(::foundation::core::niche_key<Slot> const&) const noexcept {
        return raw == 0xFFFFFFFFu;
    }
};

class Owner;

using StashSlot = ::foundation::core::Atomic<Slot, ::foundation::core::SoleFiller<Owner, Role>>;

class Owner final {
public:
    [[nodiscard]] bool fill(StashSlot& slot) noexcept {
        return slot.fill(::foundation::SoleWriterProof<Owner, Role>{}, Slot{1}).is_none();
    }
};

class OtherOwner final {
public:
    [[nodiscard]] bool fill(StashSlot& slot) noexcept {
        return slot.fill(::foundation::SoleWriterProof<OtherOwner, Role>{}, Slot{2}).is_none();
    }
};

}  // namespace

int main() {
    StashSlot slot{};
    bool const is_filled = Owner{}.fill(slot);
    bool const is_other_filled = OtherOwner{}.fill(slot);
    return is_filled && is_other_filled ? 0 : 1;
}
