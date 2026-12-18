// Negative-compile test.  This file must fail to compile.
//
// The meaning of an einval of MADV_POPULATE_WRITE takes the proof of the row
// advise_populate_write.  The proof of another row states another fact, so
// it does not pass.
//
// Expected diagnostic: no conversion of the proof of pagemap_scan to the
// proof of advise_populate_write.

#include <foundation/os/PageSource.h>

namespace {

[[maybe_unused]] foundation::os::PopulateEinval
attempt(foundation::os::FlagAdmitted<foundation::os::KernelFlag::pagemap_scan> const& scan) {
    return foundation::os::einval_with_populate(scan);
}

}  // namespace

int main() { return 0; }
