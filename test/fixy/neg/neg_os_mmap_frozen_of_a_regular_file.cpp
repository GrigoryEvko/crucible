// The share Frozen takes only a frozen kind.  The pack form of mint_mmap with
// the share Frozen refuses the borrow of a regular file, so no map states a
// proof that its file does not hold.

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
using ReadOnly = fixy::atom::mmap::with_prot<fixy::mmap::prot::ReadOnly>;
using Frozen = fixy::atom::mmap::with_share<fixy::mmap::share::Frozen>;
using OpenReadOnly = fixy::atom::fs::mode<fs::open_mode::ReadOnly>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    auto const owner = foundation::permissions::mint_permission_root<FileRegion>();
    fs::FileOf<OpenReadOnly> const file{};
    [[maybe_unused]] auto refused =
        fixy::mmap::mint_mmap<ReadOnly, Frozen>(ctx, owner, file.ref(), foundation::core::ByteCount{4096});
    return 0;
}
