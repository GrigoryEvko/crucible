// replace_file_at carries its own requires-clause, CtxFitsReplaceAt, so a
// context without Block is refused at its signature.  The write, the two
// syncs and the rename of a replace each wait on the disk.

#include <fixy/os/Fs.h>

#include <cstddef>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO but not Block: the row of the cold init context.
using IoOnlyCtx = eff::ExecCtx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::Alloc, eff::Effect::IO>>;
}  // namespace

int main() {
    IoOnlyCtx ctx{eff::testing::init()};
    fs::DirectoryHandle const dir{};
    [[maybe_unused]] auto r = fs::replace_file_at<fs::atomicity::Rename>(ctx, dir.ref(), "fixy-neg-replace",
                                                                         foundation::core::View<std::byte const>{});
    return 0;
}
