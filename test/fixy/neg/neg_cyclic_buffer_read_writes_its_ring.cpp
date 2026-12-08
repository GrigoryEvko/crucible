// A body of the read door with_slot of a ring captures the ring by a
// reference that is not const and pushes, which claims the slot that the body
// reads and writes a new element there.  The arm gate of the read refuses a
// body that reaches a writer of a ring of the type of the receiver.

#include <fixy/Core.h>
#include <fixy/CyclicBuffer.h>

#include <cstdint>

int main() {
    ::fixy::CyclicBuffer<std::uint64_t, 1> ring{};
    ring.push(std::uint64_t{1});
    auto const& reader = ring;
    std::uint64_t const read =
        reader.with_slot(reader.slot_back(::fixy::index<0>()), [&ring](std::uint64_t const& value) noexcept {
            ring.push(std::uint64_t{2});
            return value;
        });
    return static_cast<int>(read);
}
