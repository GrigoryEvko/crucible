// A directory that open_directory_at opens beneath a root of a reader holds
// the rights of that root, lookup and list, and no create (fixy/os/Fs.h).  So
// the make of a directory takes no borrow of such a child, and a child never
// holds more rights than its parent.

#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO and Block: the row of each call of the file surface.
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    fs::ReadRootHandle const root{};
    auto const child = fs::open_directory_at(ctx, root.ref(), "child").expect("the child opens");
    [[maybe_unused]] auto made = fs::make_directory_at(ctx, child.ref(), "inner");
    return 0;
}
