// mint_directory_lock opens the directory again beneath its borrow, so the
// borrow holds the lookup right.  A borrow with the sync right alone is refused
// at the requires-clause.

#include <fixy/os/DirectoryLock.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO and Block: the row of the call.
using IoBlockCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    fs::DirectoryHandle const dir{};
    [[maybe_unused]] auto r =
        fs::mint_directory_lock(ctx, dir.ref().restrict<fixy::os::RightSet::sync>(), fs::LockReach::local_file_system);
    return 0;
}
