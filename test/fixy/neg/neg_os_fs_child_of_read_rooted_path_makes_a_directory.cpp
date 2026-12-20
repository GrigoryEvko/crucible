// A directory that open_directory_at opens at a RootedPath of a root of a
// reader holds the rights of that root, lookup and list, and no create
// (fixy/os/Fs.h).  So the make of a directory takes no borrow of such a
// child, and a child never holds more rights than its root.
//
// The function takes the RootedPath by reference, because only a locate makes
// one.  The failure is the constraint of the make, at the call.

#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {

// Admits IO and Block: the row of each call of the file surface.
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;

[[maybe_unused]] void attempt(IoBlockCtx const& ctx, fs::RootedPath<fs::read_root_rights> const& path) {
    auto const child = fs::open_directory_at(ctx, path).expect("the child opens");
    [[maybe_unused]] auto made = fs::make_directory_at(ctx, child.ref(), "inner");
}

}  // namespace

int main() { return 0; }
