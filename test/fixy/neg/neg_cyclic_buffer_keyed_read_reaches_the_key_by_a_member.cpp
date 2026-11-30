// A read of a slot of a held ring, whose body captures an object that holds a
// reference to the ring.  A method of that object claims each slot, and the
// claims end the element that the body reads.  The read door refuses a body
// that reaches the ring, also through a member.

#include <fixy/Core.h>
#include <fixy/CyclicBuffer.h>

#include <cstdint>
#include <utility>

struct Step {
    ::fixy::HeapArray<std::uint64_t> items{};
};

template <class Ring>
struct Claimer {
    Ring& ring;

    void claim_each_slot() const noexcept {
        ring.with_fresh_claim([](Step&) noexcept {});
        ring.with_fresh_claim([](Step&) noexcept {});
    }
};

int main() {
    auto ring = ::fixy::mint_keyed(::fixy::cyclic_buffer_owner<Step, 2>);
    Claimer const claimer{ring};
    return std::as_const(ring).with_slot(ring.next_slot(), [&claimer](Step const& step) noexcept {
        auto const items = step.items.view();
        claimer.claim_each_slot();
        return items.size() == 0 ? 0 : 1;
    });
}
