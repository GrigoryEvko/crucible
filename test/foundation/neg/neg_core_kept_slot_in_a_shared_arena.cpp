// An object of a shared arena that keeps a share of its own arena.  The ring would keep the arena open
// for ever.  The object takes no build key, so the slot refuses it as its holder.

#include "../shared_arena_rig.h"

#include <utility>

namespace {
struct Ring final {
    explicit Ring(KernelShare kept) noexcept : slot{::foundation::core::kept_slot_key<Ring, KernelTag>{}, *this} {
        slot.publish(std::move(kept));
    }
    KernelSlot slot;
};
}  // namespace

int main() {
    auto kernels = ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock);
    auto const ring = kernels.make<Ring const>(kAlloc, kernels.make<Kernel const>(kAlloc, Kernel::of(3)));
    return ring.ref()->slot.is_published() ? 0 : 1;
}
