// A HeapCount holds its element type, and its bound is the bound of that
// element.  So a count of four std::uint32_t elements is no count of a
// HeapArray<std::uint64_t>: the mint of the array finds no door for it.

#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

int main() {
    auto const array = ::foundation::core::mint_heap_array<std::uint64_t>(
        ::foundation::effects::testing::test().alloc, ::foundation::core::HeapCount<std::uint32_t>::constant<4>(),
        std::uint64_t{0});
    return static_cast<int>(array.size());
}
