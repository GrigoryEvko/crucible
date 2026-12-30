// Negative-compile test. This file must fail to compile.
//
// A planned pool holds no block, so a pooled slot has no address and no bytes.
// Each door that gives one takes the proof of a backed pool, and the proof of a
// planned pool does not convert to it.

#include <crucible/PoolAllocator.h>

[[maybe_unused]] static bool reads_an_address(crucible::PoolAllocator const& pool) {
    auto const planned = pool.mint_planned_view(::foundation::effects::testing::foreground<crucible::Vigil>());
    return pool.slot_ptr(crucible::SlotId{0}, planned).is_some();
}

[[maybe_unused]] static bool reads_the_bytes(crucible::PoolAllocator const& pool) {
    auto const planned = pool.mint_planned_view(::foundation::effects::testing::foreground<crucible::Vigil>());
    return pool.slot_view<float>(crucible::SlotId{0}, planned).is_some();
}

int main() { return 0; }
