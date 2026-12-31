// A Ref out of a word of a table is read after the table ends.  The end of the word released the last
// share of the arena of the kernel.

#include "../shared_arena_rig.h"

#include <foundation/core/KeptWord.h>

namespace {
struct Table final {
    ::foundation::core::KeptWord<Kernel const, KernelTag, Table> word{};
};
}  // namespace

int main() {
    ::foundation::core::Option<KernelRef> late = ::foundation::core::none;
    {
        Table table{};
        table.word.publish(
            ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock).make<Kernel const>(kAlloc, Kernel::of(1)));
        late = table.word.observe();
    }
    return late.is_some() ? 0 : 1;
}
