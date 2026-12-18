// Negative-compile test.  This file must fail to compile.
//
// The mint of a proof takes only a flag of the floor table, so judge_flag has
// a row for it.  A system call is a row of another table, and its enumerator
// makes no proof of a flag.
//
// Expected diagnostic: no mint_flag_admitted takes a Syscall as its flag.

#include <foundation/os/FlagAdmitted.h>
#include <foundation/os/Syscall.h>

int main() {
    return foundation::os::mint_flag_admitted<foundation::os::Syscall::getpid>(foundation::os::running_kernel())
                   .is_some()
             ? 0
             : 1;
}
