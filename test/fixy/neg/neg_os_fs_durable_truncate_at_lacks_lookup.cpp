// mint_durable_truncate_file_at opens its name beneath a directory, so the
// borrow of the directory holds the rights of the open.  A borrow with the
// sync right alone is refused at the requires-clause.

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
        fs::mint_durable_truncate_file_at(ctx, dir.ref().restrict<fixy::os::RightSet::sync>(), "fixy-neg-fs");
    return 0;
}
