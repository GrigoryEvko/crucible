// mint_durable_file_at opens a file and later syncs it, and a sync can wait in
// the kernel.  So a context without Block is refused at the signature of the
// mint.

#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO but not Block: the row of the cold init context.
using IoOnlyCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::Alloc, eff::Effect::IO>>;

[[maybe_unused]] int open_file(fs::ProcRootRef proc) {
    IoOnlyCtx ctx{eff::testing::init()};
    fs::DirectoryHandle const dir{};
    auto opened = fs::mint_durable_file_at<fs::atomicity::Rename>(ctx, proc, dir.ref());
    return opened.is_ok() ? 0 : 1;
}
}  // namespace
