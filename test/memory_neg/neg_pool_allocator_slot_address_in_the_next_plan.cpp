// Negative-compile test. This file must fail to compile.
//
// The address of a slot borrows the pool.  The next plan of a pool can start on the same block, so
// an address of the plan before would name a byte of another slot.  The detach of the block ends
// each address of the old plan, also when the pool has the same block again after it.

#include <crucible/PoolAllocator.h>

#include <utility>

[[maybe_unused]] static bool reads_an_address_in_the_next_plan(crucible::PoolAllocator& pool,
                                                               crucible::MemoryPlan const& next_plan) {
    auto const backed = pool.mint_backed_view(::foundation::effects::testing::foreground<crucible::Vigil>())
                            .expect("the pool is backed");
    auto const address = pool.slot_ptr(crucible::SlotId{0}, backed);
    crucible::PoolBlock block = pool.detach();
    bool const is_started =
        pool.start_plan(::foundation::effects::testing::test().alloc, next_plan, std::move(block)).is_ok();
    return is_started && address.is_some();
}

int main() { return 0; }
