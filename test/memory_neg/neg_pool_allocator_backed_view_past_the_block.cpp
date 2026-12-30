// Negative-compile test. This file must fail to compile.
//
// The proof of a backed pool borrows the pool.  A destroy ends the block, and a
// detach takes it out, so a read with the proof of before names a block that the
// pool does not hold.

#include <crucible/PoolAllocator.h>

[[maybe_unused]] static bool reads_past_a_destroy(crucible::PoolAllocator& pool) {
    auto const backed = pool.mint_backed_view(::foundation::effects::testing::foreground<crucible::Vigil>())
                            .expect("the pool is backed");
    pool.destroy();
    return pool.slot_ptr(crucible::SlotId{0}, backed).is_some();
}

[[maybe_unused]] static bool reads_past_a_detach(crucible::PoolAllocator& pool) {
    auto const backed = pool.mint_backed_view(::foundation::effects::testing::foreground<crucible::Vigil>())
                            .expect("the pool is backed");
    crucible::PoolBlock const block = pool.detach();
    return pool.slot_ptr(crucible::SlotId{0}, backed).is_some() && block.view().size() != 0;
}

int main() { return 0; }
