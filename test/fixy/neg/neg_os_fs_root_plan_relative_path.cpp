// The plan of a root set takes an AbsolutePath (RootPlan::add of
// fixy/os/Fs.h).  A sanitized path can be relative, and the kernel reads a
// relative path from the current directory, so the plan refuses it at its
// signature.

#include <fixy/Core.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>

namespace fs = fixy::fs;
namespace src = fixy::tags::source;

int main() {
    auto const relative = fixy::sanitize_path(fixy::mint_tagged<src::External>(fixy::TextView{"tmp"}))
                              .expect("a relative text passes the sanitizer of a path");
    fs::RootPlan plan{};
    [[maybe_unused]] auto key = plan.add<fs::read_root_rights>(relative);
    return 0;
}
