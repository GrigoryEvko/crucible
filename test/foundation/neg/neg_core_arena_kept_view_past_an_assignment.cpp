// Negative-compile test. This file must fail to compile.
//
// A View of a part of a kernel comes through a temporary Ref of an ArenaKept.  The share was the
// last one, so the arena of the kernel ends when the share takes another kernel.

#include "../shared_arena_rig.h"

#include <foundation/core/Region.h>

#include <utility>

int main() {
    auto const make_share = [](std::uint64_t mark) noexcept -> KernelShare {
        return ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock)
            .make<Kernel const>(kAlloc, Kernel::of(mark));
    };
    KernelShare last = make_share(1);
    ::foundation::core::View<std::uint64_t const> const words = last.ref()->words.view();
    last = make_share(2);
    return words.size() == 8 ? 0 : 1;
}
