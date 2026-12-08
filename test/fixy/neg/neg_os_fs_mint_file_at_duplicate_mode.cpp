// A file is opened with exactly one mode.  Two mode atoms in one pack
// would fold two O_* words together; has_duplicate_mode_v is true and
// the gate refuses the instantiation.

#include <fixy/atoms/Os.h>
#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;
namespace atom_fs = fixy::atom::fs;

namespace {
// Admits IO and Block: the row every call here needs.
using IoBlockCtx =
    eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    fs::DirectoryHandle const dir{};
    [[maybe_unused]] auto r =
        fs::mint_file_at<atom_fs::mode<fs::open_mode::ReadOnly>, atom_fs::mode<fs::open_mode::WriteTruncate>>(
            ctx, dir.ref(), "fixy-neg-fs");
    return 0;
}
