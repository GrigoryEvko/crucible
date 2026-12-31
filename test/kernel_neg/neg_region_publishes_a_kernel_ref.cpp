// Negative-compile test.  This file must fail to compile.
//
// A region publishes a kernel that a lookup of the cache lent.  The Ref holds no
// share, so the arena of the kernel could end with the cache, before the region
// (crucible/DagArena.h).  lookup_share gives the share that a region keeps.
//
// Expected diagnostic: no conversion from the Ref to the share.

#include <crucible/KernelCache.h>
#include <crucible/MerkleDag.h>

namespace {

void publish_a_loan(crucible::RegionNode& region, crucible::KernelRef kernel) noexcept {
    region.compiled.publish(kernel);
}

}  // namespace

int main() {
    static_cast<void>(&publish_a_loan);
    return 0;
}
