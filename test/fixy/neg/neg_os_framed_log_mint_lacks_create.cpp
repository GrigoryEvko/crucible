// mint_framed_log_at opens or makes its file beneath a directory, syncs the
// directory and reads the file.  So the borrow of the directory holds the
// rights of the open, of the make and of the sync.  A borrow with the sync
// right alone is refused at the requires-clause.

#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO and Block: the row of the call.
using IoBlockCtx =
    eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    fs::DirectoryHandle const dir{};
    [[maybe_unused]] auto r =
        fs::mint_framed_log_at(ctx, dir.ref().restrict<fixy::os::RightSet::sync>(), "fixy-neg-fs");
    return 0;
}
