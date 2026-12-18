// Negative-compile test.  This file must fail to compile.
//
// A region that a child reads as zeros has one owner, because its reservation
// unmaps it.  A copy would unmap the region two times.
//
// Expected diagnostic: the copy constructor of the region is deleted, with
// its reason.

#include <foundation/os/PageSource.h>

[[maybe_unused]] static void copy(foundation::os::WipeOnForkRegion const& region) {
    [[maybe_unused]] foundation::os::WipeOnForkRegion const second = region;
}

int main() { return 0; }
