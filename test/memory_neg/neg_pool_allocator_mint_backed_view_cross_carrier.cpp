// Negative-compile test. This file must fail to compile.
//
// A helper that takes a CKernelTable::MutableView gets the proof that
// PoolAllocator::mint_backed_view gives.  The two are ScopedView classes of two
// carriers, so no conversion joins them.
//
// neg_pool_allocator_pooled_read_with_planned_view has the other mismatch: a
// proof of the same carrier in another state.

#include <crucible/PoolAllocator.h>
#include <crucible/CKernel.h>

static void requires_ckernel_mutable_view(crucible::CKernelTable::MutableView const&) noexcept {}

int main() {
    crucible::PoolAllocator pool;
    auto view = pool.mint_backed_view(::foundation::effects::testing::foreground<crucible::Vigil>())
                    .expect("the pool is backed");
    requires_ckernel_mutable_view(view);
    return 0;
}
