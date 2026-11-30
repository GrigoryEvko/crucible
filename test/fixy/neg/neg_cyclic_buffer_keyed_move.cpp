// A move of a held ring into a local.  If a body of a frame of the ring could
// reach the source, the end of the local would end the element that the body
// holds, and the View of its storage would read freed memory.  A held ring
// holds its own key, so it does not move.

#include <fixy/Core.h>
#include <fixy/CyclicBuffer.h>

#include <cstdint>
#include <utility>

struct Step {
    ::fixy::HeapArray<std::uint64_t> items{};
};

int main() {
    auto ring = ::fixy::mint_keyed(::fixy::cyclic_buffer_owner<Step, 2>);
    auto taken = std::move(ring);
    return taken.size() == 0 ? 0 : 1;
}
