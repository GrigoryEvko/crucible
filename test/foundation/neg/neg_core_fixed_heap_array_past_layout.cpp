// The count of a FixedHeapArray fits a layout of its element at the
// alignment.  2^37 words of eight bytes and the round-up pass the 2^40 bytes
// of the largest block, so the gate of the mint refuses the count at compile
// time.  An Index and a View of the fixed extent hold the count.

#include <foundation/core/FixedHeapArray.h>
#include <foundation/effects/Effect.h>

int main() {
    auto words = ::foundation::core::mint_fixed_heap_array<std::uint64_t, std::size_t{1} << 37>(
        ::foundation::effects::testing::test().alloc, std::uint64_t{0});
    return static_cast<int>(words.size());
}
