// commit_atomic_at<atomicity::None> renames nothing, so a success from it
// would say that a commit was made when none was.  A caller that needs no
// commit does not call commit_atomic_at, and the gate refuses None.

#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
using IoBlockCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx const ctx{eff::testing::test()};
    fs::DirectoryHandle const dir{};
    [[maybe_unused]] auto refused =
        fs::commit_atomic_at<fs::atomicity::None>(ctx, dir.ref(), "fixy-neg-none.tmp", "fixy-neg-none");
    return 0;
}
