// A Ref of an ArenaKept is read after the ArenaKept gets a different share.  The assignment gave the
// old share back, and that was the last one of its arena.

#include "../shared_arena_rig.h"

#include <utility>

int main() {
    KernelShare held =
        ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock).make<Kernel const>(kAlloc, Kernel::of(1));
    KernelShare other =
        ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock).make<Kernel const>(kAlloc, Kernel::of(2));
    KernelRef const old = held.ref();
    held = std::move(other);
    return old->is_of(1) ? 0 : 1;
}
