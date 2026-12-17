// Negative-compile test. This file must fail to compile.
//
// A taker of the cell of one filler only empties the slot (the cell of one
// filler in foundation/core/Atomic.h).  A store would fill the slot from a
// second thread, and the filler could then read the slot empty and replace a
// value that no taker took.  So the cell has no store.
//
// Expected diagnostic: the cell has no member store_release.

#include <foundation/core/Atomic.h>

#include <cstdint>

namespace {

struct Role final {};
class Owner;

struct Slot {
    std::uint32_t raw = 0;
    [[nodiscard]] static constexpr Slot niche_empty(::foundation::core::niche_key<Slot> const&) noexcept {
        return Slot{0xFFFFFFFFu};
    }
    [[nodiscard]] constexpr bool is_niche_empty(::foundation::core::niche_key<Slot> const&) const noexcept {
        return raw == 0xFFFFFFFFu;
    }
};

}  // namespace

int main() {
    ::foundation::core::Atomic<Slot, ::foundation::core::SoleFiller<Owner, Role>> slot{};
    slot.store_release(::foundation::core::Option<Slot>::some(Slot{3}));
    return slot.take().is_some() ? 0 : 1;
}
