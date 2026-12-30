// mint_durable_file_at makes a file under the directory and later puts it at
// a name, so the borrow of the directory holds the create, the remove, the
// lookup and the sync rights.  A borrow with the sync right alone is refused
// at the signature of the mint.

#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO and Block: the row of the call.
using IoBlockCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;

[[maybe_unused]] int open_file(fs::ProcRootRef proc) {
    IoBlockCtx ctx{eff::testing::test()};
    fs::DirectoryHandle const dir{};
    auto opened =
        fs::mint_durable_file_at<fs::atomicity::Rename>(ctx, proc, dir.ref().restrict<fixy::os::RightSet::sync>());
    return opened.is_ok() ? 0 : 1;
}
}  // namespace
