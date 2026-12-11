// A frozen map states that no process changes its bytes.  A regular file has
// no such proof, because another process can write it or make it shorter, so
// mint_frozen_map takes no borrow of a File.

#include <fixy/os/Fs.h>
#include <fixy/os/Mmap.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
struct FileRegion final {
    using permission_row = eff::Row<>;
};
// Admits IO and Block: the row of a mapping.
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
using ReadOnly = fixy::atom::fs::mode<fs::open_mode::ReadOnly>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    auto const owner = foundation::permissions::mint_permission_root<FileRegion>();
    fs::FileOf<ReadOnly> const file{};
    [[maybe_unused]] auto refused =
        fixy::mmap::mint_frozen_map(ctx, owner, file.ref(), foundation::core::ByteCount{4096});
    return 0;
}
