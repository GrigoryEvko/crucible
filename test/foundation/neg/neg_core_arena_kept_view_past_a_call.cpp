// Negative-compile test. This file must fail to compile.
//
// A View of a part of a kernel comes through a temporary Ref of an ArenaKept.  The share was the
// last one, and the call takes it, so the arena of the kernel ends in the call.

#include "../shared_arena_rig.h"

#include <foundation/core/Region.h>

#include <utility>

namespace {

void end_share(KernelShare&& share) noexcept { KernelShare const last = std::move(share); }

}  // namespace

int main() {
    KernelShare last =
        ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock).make<Kernel const>(kAlloc, Kernel::of(1));
    ::foundation::core::View<std::uint64_t const> const words = last.ref()->words.view();
    end_share(std::move(last));
    return words.size() == 8 ? 0 : 1;
}
