// The sorted listing over the handle of a directory keeps its entries in
// storage of the allocation door (the listings of fixy/os/Fs.h).  So
// list_entries asks for a context that owns Alloc, and a context of IO,
// Block and Nondet alone makes no list.

#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO, Block and Nondet, and no Alloc.
using ReadCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
}  // namespace

int main() {
    ReadCtx ctx{eff::testing::test()};
    fs::DirectoryHandle const dir{};
    auto const listed = fs::list_entries(ctx, dir.ref(), foundation::os::EntryBound::constant<4>());
    return static_cast<int>(listed.is_ok());
}
