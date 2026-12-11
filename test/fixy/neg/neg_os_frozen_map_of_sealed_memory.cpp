// Sealed memory keeps its size, but each process with a number of it can
// write its bytes.  So it is no frozen kind, and mint_frozen_map takes no
// borrow of it.

#include <fixy/os/Fs.h>
#include <fixy/os/Mmap.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
struct SealedRegion final {
    using permission_row = eff::Row<>;
};
// Admits IO and Block: the row of a mapping.
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    auto const owner = foundation::permissions::mint_permission_root<SealedRegion>();
    fs::SealedMemory const memory{};
    [[maybe_unused]] auto refused =
        fixy::mmap::mint_frozen_map(ctx, owner, memory.ref(), foundation::core::ByteCount{4096});
    return 0;
}
