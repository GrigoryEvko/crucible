// Negative-compile test.  This file must fail to compile.
//
// A kernel of a lookup is read after the cache ends.  The cache held the last
// share of the arena of the kernel, so the kernel ended with it.  lookup_share
// gives a share that can outlive the cache.
//
// Expected diagnostic: a borrow of the cache after the end of its scope.

#include <crucible/KernelCache.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::KernelCache::FoundKernel late{};
    {
        crucible::KernelCache cache{test.alloc, 16};
        late = cache.lookup(test.nondet, crucible::ContentHash{1}, crucible::RowHash{0});
    }
    return late.is_some() ? 1 : 0;
}
