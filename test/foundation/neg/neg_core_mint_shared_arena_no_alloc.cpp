// The mint of a shared arena takes a block of the heap, so it asks the capability Alloc.  The tag
// of Nondet gives no such right.

#include "../shared_arena_rig.h"

int main() {
    auto const kernels =
        ::foundation::core::mint_shared_arena<KernelTag>(::foundation::effects::testing::test().nondet, kBlock);
    return kernels.shares() == 1 ? 0 : 1;
}
