// A node publishes a Ref of a kernel.  The Ref holds no share, so the arena of the kernel could
// end before the node.  Only an ArenaKept goes into a slot.

#include "../shared_arena_rig.h"

int main() {
    auto nodes = ::foundation::core::mint_bump_arena<NodeTag>(kBlock);
    auto kernels = ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock);
    KernelShare const kept = kernels.make<Kernel const>(kAlloc, Kernel::of(1));
    nodes.make<Node>(kAlloc)->compiled.publish(kept.ref());
    return 0;
}
