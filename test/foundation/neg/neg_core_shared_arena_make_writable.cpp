// A shared arena makes a kernel that each owner of a share could write.  Two owners can be on two
// threads, so one of them could read the kernel while the other one writes it.  The construction
// is the one write of a Kernel const.

#include "../shared_arena_rig.h"

int main() {
    auto kernels = ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock);
    static_cast<void>(kernels.make<Kernel>(kAlloc, Kernel::of(1)));
    return 0;
}
