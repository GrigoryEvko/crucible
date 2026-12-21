// The plan of a root set has no default rights (RootPlan::add of
// fixy/os/Fs.h).  A plan states the rights of each root, so an add that
// states none does not compile, and no root gets the rights to create and to
// remove without asking for them.

#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>

namespace fs = fixy::fs;

int main() {
    fs::RootPlan plan{};
    [[maybe_unused]] auto key = plan.add(fixy::absolute_path("/tmp"));
    return 0;
}
