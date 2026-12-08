// A body of update of a ring captures the ring and updates the same slot
// through a helper.  The outer door then puts back its own copy, and the step
// of the helper is lost.  The arm gate of update refuses a body that reaches a
// writer of a ring of the type of the receiver.

#include <fixy/Core.h>
#include <fixy/CyclicBuffer.h>

#include <cstdint>

namespace {

using Ring = ::fixy::CyclicBuffer<std::uint64_t, 4>;

void add_ten(Ring& ring, ::fixy::Index<4> slot) noexcept {
    ring.update(slot, [](std::uint64_t& element) noexcept { element += 10; });
}

}  // namespace

int main() {
    Ring ring{};
    ring.push(std::uint64_t{1});
    ::fixy::Index<4> const slot = ring.slot_back(::fixy::index<0>());
    ring.update(slot, [&ring, slot](std::uint64_t& element) noexcept {
        add_ten(ring, slot);
        element += 5;
    });
    return static_cast<int>(ring.size());
}
