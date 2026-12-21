// The plan of a root set takes an AbsolutePath, a path of the tag Sanitized
// (RootPlan::add of fixy/os/Fs.h).  A path minted at the trust boundary
// carries tags::source::External until it has been through the sanitizer, and
// there is no conversion between the two tags: the laundering is the only
// edge.

#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <foundation/os/PathText.h>

namespace fs = fixy::fs;
namespace src = fixy::tags::source;

int main() {
    fs::RootPlan plan{};
    [[maybe_unused]] auto key =
        plan.add<fs::read_root_rights>(fixy::mint_tagged<src::External>(foundation::os::AbsolutePathText<4096>{}));
    return 0;
}
