// Negative-compile test. This file must fail to compile.
//
// A reference to one word of a kernel comes through a temporary Ref of an ArenaKept and the cursor
// of its words.  The share was the last one, so the arena of the kernel ends when the share takes
// another kernel.

#include "../shared_arena_rig.h"

#include <utility>

int main() {
    auto const make_share = [](std::uint64_t mark) noexcept -> KernelShare {
        return ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock)
            .make<Kernel const>(kAlloc, Kernel::of(mark));
    };
    KernelShare last = make_share(1);
    std::uint64_t const& word = *last.ref()->words.begin();
    last = make_share(2);
    return word == 1 ? 0 : 1;
}
