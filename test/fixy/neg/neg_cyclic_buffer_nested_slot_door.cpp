// A body of the claim door of a held ring captures the ring and opens the slot
// door of the slot that the claim lends.  The two bodies would hold two writers
// of one slot.  The door refuses a body that reaches the ring.

#include <fixy/CyclicBuffer.h>

#include <cstdint>

int main() {
    auto ring = ::fixy::mint_keyed(::fixy::cyclic_buffer_owner<std::uint64_t, 4>);
    ring.with_claim([&ring](std::uint64_t& claimed) noexcept {
        ring.with_slot(ring.slot_back(::fixy::index<0>()), [](std::uint64_t& again) noexcept { again = 2; });
        claimed = 1;
    });
    return 0;
}
