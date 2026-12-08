// Negative-compile test.  This file must fail to compile.
//
// The write of FpScope is private, so code outside the scope cannot reach
// it through the name of the class either.

#include <foundation/core/FpMode.h>
#include <foundation/os/FpControl.h>

int main() {
    using Scope = ::foundation::os::FpScope<::foundation::core::kFpModeFlushToZero>;
    Scope::write_(::foundation::os::FpControlWord::read().with_mode(::foundation::core::kFpModeFlushToZero));
    return 0;
}
