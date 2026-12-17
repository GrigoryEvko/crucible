// Negative-compile test.  This file must fail to compile.
//
// The mint of a proof takes only a flag of the floor table, so judge_flag has
// a row for it.  A number in the braces of KernelFlag names no row.
//
// Expected diagnostic: the constraint FloorFlag refuses the flag.

#include <foundation/os/FlagAdmitted.h>

int main() {
    constexpr foundation::os::KernelFlag flag{250};
    return foundation::os::mint_flag_admitted<flag>(foundation::os::running_kernel()).is_some() ? 0 : 1;
}
