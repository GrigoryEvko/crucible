// A copy of an ArenaKept would name the object with no share of its own, or it would take the
// share where no reader sees the step.

#include "../shared_arena_rig.h"

int main() {
    auto kernels = ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock);
    KernelShare const kept = kernels.make<Kernel const>(kAlloc, Kernel::of(1));
    KernelShare const second = kept;
    return second.ref()->is_of(1) ? 0 : 1;
}
