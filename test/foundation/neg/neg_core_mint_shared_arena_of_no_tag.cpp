// The mint of a shared arena takes a named tag of an arena.  A class with no mark of an arena
// names no owner, so a Ref with it as its brand would fit no rule.

#include "../shared_arena_rig.h"

int main() {
    static_cast<void>(::foundation::core::mint_shared_arena<Kernel>(kAlloc, kBlock));
    return 0;
}
