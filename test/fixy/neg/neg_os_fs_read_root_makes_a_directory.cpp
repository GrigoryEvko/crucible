// A root of a reader holds the rights lookup and list, and no create
// (read_root_rights of fixy/os/Fs.h).  The make of a directory asks for the
// create right, so it takes no borrow of a root of a reader.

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
    [[maybe_unused]] auto made = fs::make_directory_at(ctx, root.ref(), "inner");
    return 0;
}
