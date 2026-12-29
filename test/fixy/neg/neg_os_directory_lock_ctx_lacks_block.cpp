// mint_directory_lock opens the directory, and the open can park the caller on
// the disk.  So a context without Block is refused at the requires-clause of the
// mint.

#include <fixy/os/DirectoryLock.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO but not Block: the row of the cold init context.
using IoOnlyCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::Alloc, eff::Effect::IO>>;
}  // namespace

int main() {
    IoOnlyCtx ctx{eff::testing::init()};
    fs::DirectoryHandle const dir{};
    [[maybe_unused]] auto r = fs::mint_directory_lock(ctx, dir.ref(), fs::LockReach::local_file_system);
    return 0;
}
