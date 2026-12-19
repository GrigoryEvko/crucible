// The listing over the handle of a directory gives the entries in the order
// of the kernel, which changes from host to host (the listings of
// fixy/os/Fs.h).  So for_each_entry asks for a context that owns Nondet, and
// a context of IO and Block alone lists no directory.

#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO and Block, and no Nondet.
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    fs::DirectoryHandle const dir{};
    auto const listed = fs::for_each_entry(
        ctx, dir.ref(), [](foundation::os::DirectoryEntry const&) noexcept { return foundation::os::Visit::proceed; });
    return static_cast<int>(listed.is_ok());
}
