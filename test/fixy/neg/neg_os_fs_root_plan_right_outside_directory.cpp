// A root holds only rights of a directory (RootRights of fixy/os/Fs.h).  The
// read right is a right of a file, so a plan that asks for it for a root does
// not compile.

#include <fixy/os/Fs.h>
#include <fixy/os/Handle.h>
#include <fixy/os/Path.h>

namespace fs = fixy::fs;

int main() {
    fs::RootPlan plan{};
    [[maybe_unused]] auto key = plan.add<fixy::os::RightSet::read>(fixy::absolute_path("/tmp"));
    return 0;
}
