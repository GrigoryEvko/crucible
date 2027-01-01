// Negative-compile test. This file must fail to compile.
//
// A View of a part of a kernel comes through the star of a temporary Ref of an ArenaKept.  The
// share was the last one, so the arena of the kernel ends with the scope of the share.

#include "../shared_arena_rig.h"

#include <foundation/core/Region.h>

int main() {
    ::foundation::core::View<std::uint64_t const> words{};
    {
        KernelShare const last =
            ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock).make<Kernel const>(kAlloc, Kernel::of(1));
        words = (*last.ref()).words.view();
    }
    return words.size() == 8 ? 0 : 1;
}
