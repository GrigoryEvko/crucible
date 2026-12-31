// A slot on a frame that names a node of an arena.  The slot is no part of the node, so no arena has it
// on its list, and its share would stay for ever.  Only a member of the node builds the key.

#include "../shared_arena_rig.h"

int main() {
    auto nodes = ::foundation::core::mint_bump_arena<NodeTag>(kBlock);
    auto const node = nodes.make<Node>(kAlloc);
    KernelSlot const loose{::foundation::core::kept_slot_key<Node, NodeTag>{}, *node};
    return loose.is_published() ? 1 : 0;
}
