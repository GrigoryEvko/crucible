// Negative-compile test.  This file must fail to compile.
//
// The mint of a proof judges the row of the flag on a release of the kernel.
// A bare number names no release, so the mint does not take one.
//
// Expected diagnostic: no mint_flag_admitted takes an int as its release.

#include <foundation/os/FlagAdmitted.h>

int main() {
    return foundation::os::mint_flag_admitted<foundation::os::KernelFlag::pagemap_scan>(670).is_some() ? 0 : 1;
}
