// mint_durable_truncate_file_at carries its own requires-clause over the three
// atoms it fixes, so a context without Block is refused at this signature
// rather than one layer down inside mint_file_at.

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
    [[maybe_unused]] auto r = fs::mint_durable_truncate_file_at(ctx, dir.ref(), "fixy-neg-fs");
    return 0;
}
