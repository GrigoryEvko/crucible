// A helper takes a held ring and writes a slot.  A body of the claim door
// captures the ring and calls the helper, as the route of a second writer
// through a callee does.  The gate of a held ring refuses a body that reaches
// the ring, so no code in the body opens a second door of it.

#include <fixy/CyclicBuffer.h>

#include <cstdint>

namespace {

template <class Ring>
void write_a_second_slot(Ring& ring) noexcept {
    ring.with_slot(ring.slot_back(::fixy::index<0>()), [](std::uint64_t& slot) noexcept { slot = 2; });
}

}  // namespace

int main() {
    auto ring = ::fixy::mint_keyed(::fixy::cyclic_buffer_owner<std::uint64_t, 4>);
    ring.with_claim([&ring](std::uint64_t& claimed) noexcept {
        write_a_second_slot(ring);
        claimed = 1;
    });
    return 0;
}
