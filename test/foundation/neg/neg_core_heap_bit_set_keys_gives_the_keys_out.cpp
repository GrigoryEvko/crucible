// The frame door with_keys of a HeapBitSet refuses a body that gives the walk
// of the keys out of the frame.
//
// Violation: the body returns the walk of the keys by reference.  The walk
// borrows the words of the set, so the reference would outlive the frame.
//
// Expected diagnostic: BorrowsOnlyFromCalls of foundation/core/Choice.h refuses the
// result, which is a reference.  Thus the call finds no door with_keys.

#include <foundation/core/BitSet.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {
struct SlotTag final {};
}  // namespace

int main() {
    using Count = ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>;
    auto const set =
        ::foundation::core::mint_heap_bit_set<SlotTag>(::foundation::effects::testing::test().alloc, Count{8});
    auto const& kept = set.with_keys([](auto const& keys) noexcept -> auto const& { return keys; });
    return static_cast<int>(sizeof(kept));
}
