// A class holds a keyed holder as a public member, and a function that is no
// member opens the element door of the holder with a body that captures the
// object of the class.  The body could give the holder new storage through the
// object.  The walk of the gate goes from the object to its holder and to the
// key of the holder, so the gate of the key refuses the body.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace core = ::foundation::core;

namespace {

struct SlotsBrand final {};

struct SlotList {
    core::Keyed<core::HeapArray<std::uint64_t>, SlotsBrand> slots{};
    std::size_t next = 0;
};

[[nodiscard]] core::HeapArray<std::uint64_t> mint_storage() noexcept {
    return core::mint_heap_array(::foundation::effects::testing::test().alloc,
                                 core::HeapCount<std::uint64_t>::constant<4>(), std::uint64_t{0});
}

void write_next(SlotList& list) noexcept {
    list.slots.with_element(
        list.next,
        [&list](std::uint64_t& slot) noexcept {
            list.slots.replace(mint_storage());
            slot = 3;
        },
        [] noexcept {});
}

}  // namespace

int main() {
    SlotList list{};
    list.slots.replace(mint_storage());
    write_next(list);
    return static_cast<int>(list.slots.size());
}
