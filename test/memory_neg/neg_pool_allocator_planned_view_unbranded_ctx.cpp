// Negative-compile test. This file must fail to compile.
//
// The proof of a planned pool is minted only from the foreground context of
// a Vigil's producer claim.  A context that names no claim states only
// that some thread holds some claim, so the gate refuses it.

#include <crucible/PoolAllocator.h>

int main() {
    crucible::PoolAllocator pool;
    auto pv = pool.mint_planned_view(::foundation::effects::testing::foreground());
    (void)pv;
    return 0;
}
