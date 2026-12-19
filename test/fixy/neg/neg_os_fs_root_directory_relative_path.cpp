// open_root_directory takes an AbsolutePath.  A sanitized path can be
// relative, and the kernel reads a relative path from the current directory,
// so the root door refuses it at its signature.

#include <fixy/Core.h>
#include <fixy/os/Path.h>
#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;
namespace src = fixy::tags::source;

namespace {
// Admits IO and Block: the row every call here needs.
using IoBlockCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    auto const relative = fixy::sanitize_path(fixy::mint_tagged<src::External>(fixy::TextView{"tmp"}))
                              .expect("a relative text passes the sanitizer of a path");
    [[maybe_unused]] auto opened = fs::open_root_directory<fs::read_root_rights>(ctx, relative);
    return 0;
}
