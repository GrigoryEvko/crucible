// Negative-compile test.  This file must fail to compile.
//
// The one write of the FP register in the base is a private member of
// FpScope.  A write outside a scope left the epoch of the innermost scope as
// it was, while the register held another mode, so no free door writes the
// register.

#include <foundation/core/FpMode.h>
#include <foundation/os/FpControl.h>

int main() {
    ::foundation::os::write_fp_control(
        ::foundation::os::FpControlWord::read().with_mode(::foundation::core::kFpModeFlushToZero));
    return 0;
}
