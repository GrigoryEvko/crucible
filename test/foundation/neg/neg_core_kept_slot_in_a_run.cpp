// A run of slots in an arena.  The arena has no list of the elements of a run, so their shares would
// stay for ever.

#include "../shared_arena_rig.h"

int main() {
    auto nodes = ::foundation::core::mint_bump_arena<NodeTag>(kBlock);
    auto const node = nodes.make<Node>(kAlloc);
    auto const run = nodes.build_array<KernelSlot>(
        kAlloc, ::foundation::core::ElementCount{2}, [node](::foundation::core::RunStart) noexcept {
            return KernelSlot{::foundation::core::kept_slot_key<Node, NodeTag>{}, *node};
        });
    return static_cast<int>(run.size());
}
