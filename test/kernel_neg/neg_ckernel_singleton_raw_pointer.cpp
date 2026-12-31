// Negative-compile test. This file must fail to compile.
//
// A consumer that keeps the kernel table of the process takes the Ref that
// ref_of_static<^^global_ckernel_table>() gives.  A raw pointer does not tell
// how long its table lives, so it does not convert to that Ref.

#include <crucible/CKernel.h>
#include <fixy/Core.h>

using ProcessTable = ::fixy::Ref<crucible::CKernelTable, ::fixy::StaticStorageBrand>;

static void keep_table(ProcessTable) {}

int main() {
    keep_table(&crucible::global_ckernel_table);
    return 0;
}
