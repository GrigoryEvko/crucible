// A Ref of an ArenaKept is read after the ArenaKept ends.  The share of it was the last one, so
// the arena of the kernel ended there too.

#include "../shared_arena_rig.h"

int main() {
    ::foundation::core::Option<KernelRef> late = ::foundation::core::none;
    {
        KernelShare const last =
            ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock).make<Kernel const>(kAlloc, Kernel::of(1));
        late = ::foundation::core::some(last.ref());
    }
    return late.is_some() ? 0 : 1;
}
