// Negative-compile test. This file must fail to compile.
//
// The readers of the process keep the address of the published table, and a
// local table ends with the frame of its function.  ref_of_static of
// foundation/core/Ref.h reads from the reflection that the table belongs to a
// function, so the publication does not compile.
//
// Distinct mismatch class from
// test/kernel_neg/neg_publish_static_ckernel_table_temporary.cpp:
//   * This fixture: the template argument is the reflection of a local object.
//   * Companion: the template argument is a temporary.

#include <crucible/CKernel.h>

int main() {
    const crucible::StaticCKernelTable local{};
    // must fail: the table is a local object.
    crucible::publish_static_ckernel_table<^^local>();
    return 0;
}
