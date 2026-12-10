// mint_framed_log_at opens a durable log and reads its tail, and each of the
// two can park the caller on the disk.  So a context without Block is
// refused at the requires-clause of the mint.

#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO but not Block: the row of the cold init context.
using IoOnlyCtx = eff::ExecCtx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::Alloc, eff::Effect::IO>>;
}  // namespace

int main() {
    IoOnlyCtx ctx{eff::testing::init()};
    fs::DirectoryHandle const dir{};
    [[maybe_unused]] auto r = fs::mint_framed_log_at(ctx, dir.ref(), "fixy-neg-fs");
    return 0;
}
