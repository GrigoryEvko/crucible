// Negative-compile test. This file must fail to compile.
//
// A consumer that keeps the kernel table of the process takes the Ref that
// ref_of_static<^^global_ckernel_table>() gives.  The table below is a local of
// main, and the Ref of to() has a fresh brand.  So the consumer does not take it.
//
// Expected diagnostic: no conversion from the Ref of the local table to the Ref
// with the brand of static storage.

#include <crucible/CKernel.h>
#include <fixy/Core.h>

using ProcessTable = ::fixy::Ref<crucible::CKernelTable, ::fixy::StaticStorageBrand>;

static void keep_table(ProcessTable) {}

int main() {
    crucible::CKernelTable table{};
    auto local = ::fixy::to(table);
    keep_table(local);
    return 0;
}
