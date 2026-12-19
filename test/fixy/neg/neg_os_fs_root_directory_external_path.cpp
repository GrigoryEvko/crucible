// open_root_directory takes an AbsolutePath, a path of the tag Sanitized.  A
// path minted at the trust boundary carries tags::source::External until it
// has been through the sanitizer, and there is no conversion between the two
// tags: the laundering is the only edge.

#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <foundation/os/PathText.h>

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
    [[maybe_unused]] auto opened = fs::open_root_directory<fs::read_root_rights>(
        ctx, fixy::mint_tagged<src::External>(foundation::os::AbsolutePathText<4096>{}));
    return 0;
}
