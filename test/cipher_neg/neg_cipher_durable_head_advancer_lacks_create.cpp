// The head advancer opens a file with no name in its directory, links it at
// its commit and syncs the directory.  So the borrow of the directory holds
// the create right, and a borrow with the sync right alone is refused.

#include <crucible/cipher/CipherDurable.h>

#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;
namespace durable = crucible::cipher::durable;

namespace {
// Admits IO and Block: the row of the call.
using IoBlockCtx =
    eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    fs::DirectoryHandle const dir{};
    [[maybe_unused]] auto r = durable::mint_head_advancer(ctx, dir.ref().restrict<fixy::os::RightSet::sync>());
    return 0;
}
