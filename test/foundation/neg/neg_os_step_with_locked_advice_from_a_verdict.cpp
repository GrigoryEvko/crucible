// Negative-compile test.  This file must fail to compile.
//
// The step after a refused MADV_DONTNEED takes the proof that the kernel has
// MADV_DONTNEED_LOCKED.  A verdict of the row is no proof, so no caller takes
// the second advice on a kernel that the mint did not admit.
//
// Expected diagnostic: no conversion of a FlagVerdict to the proof.

#include <foundation/os/PageSource.h>

int main() {
    foundation::os::DecommitStep const step =
        foundation::os::step_with_locked_advice(foundation::os::Errno::einval, foundation::os::FlagVerdict::admitted);
    return step == foundation::os::DecommitStep::give_refusal ? 0 : 1;
}
