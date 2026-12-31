// A caller replaces the share of a word of a table.  The list of the replaced shares is a local
// object of the caller, so the old kernel would end before a reader of the table.  Only the class
// that holds the words and the list builds the key of the replace.

#include "../shared_arena_rig.h"

#include <foundation/core/KeptWord.h>

namespace {
struct Table final {
    ::foundation::core::KeptWord<Kernel const, KernelTag, Table> word{};
};
}  // namespace

int main() {
    Table table{};
    ::foundation::core::ReplacedShares replaced{};
    auto kernels = ::foundation::core::mint_shared_arena<KernelTag>(kAlloc, kBlock);
    table.word.replace(::foundation::core::kept_word_key<Table>{}, kAlloc,
                       kernels.make<Kernel const>(kAlloc, Kernel::of(1)), replaced);
    return 0;
}
