// The root door has no default rights (the root door of fixy/os/Fs.h).  A
// call states the rights of its root, so a call that states none does not
// compile, and no root gets the rights to create and to remove without
// asking for them.

#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO and Block: the row of the open of a root.
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    [[maybe_unused]] auto opened = fs::open_root_directory(ctx, fixy::absolute_path("/tmp"));
    return 0;
}
