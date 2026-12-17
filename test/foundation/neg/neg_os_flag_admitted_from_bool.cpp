// Negative-compile test.  This file must fail to compile.
//
// A bool makes no proof that the kernel admits a flag.  Only the mint makes
// one, after the judge of the row of the flag admitted it on a release.
//
// Expected diagnostic: no constructor of the proof takes a bool.

#include <foundation/os/FlagAdmitted.h>

int main() {
    bool const is_admitted = true;
    foundation::os::FlagAdmitted<foundation::os::KernelFlag::pagemap_scan> const proof{is_admitted};
    return proof.flag == foundation::os::KernelFlag::pagemap_scan ? 0 : 1;
}
