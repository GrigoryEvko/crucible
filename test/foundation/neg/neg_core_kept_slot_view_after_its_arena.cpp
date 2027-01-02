// Negative-compile test. This file must fail to compile.
//
// A View of a part of a kernel comes through the temporary Ref that a slot gives.  The arena of
// the slot releases the share of the slot at its end, and that was the last one.

#include "../shared_arena_rig.h"

#include <foundation/core/Region.h>

int main() {
    ::foundation::core::View<std::uint64_t const> late{};
    {
        auto nodes = ::foundation::core::mint_bump_arena<NodeTag>(kBlock);
        auto const node = nodes.make<Node>(kAlloc);
        node->compiled.publish(
            ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock).make<Kernel const>(kAlloc, Kernel::of(1)));
        late = node->compiled.observe().expect("the slot is filled")->words.view();
    }
    return late.size() == 8 ? 0 : 1;
}
