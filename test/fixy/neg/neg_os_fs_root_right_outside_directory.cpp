// A root holds only rights of a directory (RootRights of fixy/os/Fs.h).  The
// read right is a right of a file, so a root that asks for it does not
// compile, even in a context that admits the open.

#include <fixy/os/Fs.h>
#include <fixy/os/Handle.h>
#include <fixy/os/Path.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO and Block: the row of the open of a root.
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    [[maybe_unused]] auto opened = fs::open_root_directory<fixy::os::RightSet::read>(ctx, fixy::absolute_path("/tmp"));
    return 0;
}
