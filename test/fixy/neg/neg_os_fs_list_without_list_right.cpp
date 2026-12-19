// A listing over the handle of a directory asks for the right list (the
// listings of fixy/os/Fs.h).  A borrow that a restrict gave with no list
// right lists no directory, even in a context that owns each effect of the
// listing.

#include <fixy/os/Fs.h>
#include <fixy/os/Handle.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO, Block and Nondet: each effect of the listing.
using ReadCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
inline constexpr fixy::os::RightSet kNoList = fixy::os::rights_without<fs::directory_rights, fixy::os::RightSet::list>;
}  // namespace

int main() {
    ReadCtx ctx{eff::testing::test()};
    fs::DirectoryHandle const dir{};
    auto const listed =
        fs::for_each_entry(ctx, dir.ref().restrict<kNoList>(), [](foundation::os::DirectoryEntry const&) noexcept {
            return foundation::os::Visit::proceed;
        });
    return static_cast<int>(listed.is_ok());
}
