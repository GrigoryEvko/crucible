// Negative-compile test.  This file must fail to compile.
//
// The close of a child with close_range takes the proof that the kernel has
// close_range.  A verdict of the row is no proof, so no start of a program
// asks a kernel before 5.9 for close_range.
//
// Expected diagnostic: no conversion of a FlagVerdict to the proof.

#include <foundation/os/ChildProcess.h>

int main() {
    foundation::os::DescriptorClose const close = foundation::os::close_with_range(
        foundation::os::DescriptorClose::by_kernel, foundation::os::FlagVerdict::admitted);
    return close == foundation::os::DescriptorClose::by_kernel ? 0 : 1;
}
