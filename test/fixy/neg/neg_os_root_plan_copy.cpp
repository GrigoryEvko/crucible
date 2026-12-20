// A root plan takes a new id at its make, and a key names a root of the sets
// of its plan only (the root set of fixy/os/Fs.h).  A copy of a plan would
// give two plans one id, so the copy is refused.

#include <fixy/os/Fs.h>

int main() {
    fixy::fs::RootPlan const plan{};
    [[maybe_unused]] fixy::fs::RootPlan const copy{plan};
    return 0;
}
