// Negative-compile test.  This file must fail to compile.
//
// Opening /dev/ptpN is a file system call that can hold the caller, so the
// context must admit IO and Block.  The background drain context admits
// neither and is refused.

#include <crucible/topology/Ptp.h>

namespace {

// Takes the root set by reference, so nothing here builds it.
[[maybe_unused]] void attempt(::foundation::os::RootSetRef const& roots) {
    ::fixy::BgDrainCtx bg{::foundation::effects::testing::bg()};
    auto index = crucible::topology::admit_ptp_device_index(0).expect("0 is a device index");
    [[maybe_unused]] auto clock = crucible::topology::open_ptp_clock(bg, roots, index);
}

}  // namespace

int main() { return 0; }
