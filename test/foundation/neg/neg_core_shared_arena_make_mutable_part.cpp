// A shared arena makes a const object with a mutable count.  A read of the object can write the
// count, so two threads cannot read it at the same time (Shareable of foundation/Transfer.h).

#include "../shared_arena_rig.h"

namespace {
struct Counted final {
    mutable std::uint64_t reads = 0;
};
}  // namespace

int main() {
    auto kernels = ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock);
    static_cast<void>(kernels.make<Counted const>(kAlloc));
    return 0;
}
