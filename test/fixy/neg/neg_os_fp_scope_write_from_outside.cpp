// Negative-compile test.  This file must fail to compile.
//
// The write of the frame of a scope is private, so code outside the frame
// cannot reach it through the name of the class either.

#include <foundation/core/FpMode.h>
#include <foundation/os/FpControl.h>

int main() {
    using Frame = ::foundation::os::FpRegisterFrame;
    Frame::write_(::foundation::os::FpControlWord::read().with_mode(::foundation::core::kFpModeFlushToZero));
    return 0;
}
