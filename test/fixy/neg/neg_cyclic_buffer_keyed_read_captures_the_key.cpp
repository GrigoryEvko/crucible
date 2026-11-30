// A read of a slot of a held ring, whose body captures the ring by reference
// and claims each slot.  The claims end the element that the body reads.  The
// read door refuses a body that reaches the ring.

#include <fixy/Core.h>
#include <fixy/CyclicBuffer.h>

#include <cstdint>
#include <utility>

struct Step {
    ::fixy::HeapArray<std::uint64_t> items{};
};

int main() {
    auto ring = ::fixy::mint_keyed(::fixy::cyclic_buffer_owner<Step, 2>);
    return std::as_const(ring).with_slot(ring.next_slot(), [&ring](Step const& step) noexcept {
        auto const items = step.items.view();
        ring.with_fresh_claim([](Step&) noexcept {});
        ring.with_fresh_claim([](Step&) noexcept {});
        return items.size() == 0 ? 0 : 1;
    });
}
