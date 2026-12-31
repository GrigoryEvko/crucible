// A Ref out of a slot is read after the arena of the slot ends.  The arena released the share of
// the slot at its end, and that was the last one.

#include "../shared_arena_rig.h"

int main() {
    ::foundation::core::Option<KernelRef> late = ::foundation::core::none;
    {
        auto nodes = ::foundation::core::mint_bump_arena<NodeTag>(kBlock);
        auto const node = nodes.make<Node>(kAlloc);
        node->compiled.publish(
            ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock).make<Kernel const>(kAlloc, Kernel::of(1)));
        late = node->compiled.observe();
    }
    return late.is_some() ? 0 : 1;
}
