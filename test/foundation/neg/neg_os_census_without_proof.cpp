// Negative-compile test.  This file must fail to compile.
//
// The census of a span takes the proof that the kernel has PAGEMAP_SCAN.  A
// kernel before 6.7 has no such scan, so a census there does not compile in
// place of an error at run time.
//
// The reservation, the borrow of a set and the range are taken by reference,
// so nothing here has to build one.
//
// Expected diagnostic: no census takes no proof.

#include <foundation/os/PageSource.h>

namespace {

[[maybe_unused]] bool attempt(foundation::core::IO io, foundation::core::Block block,
                              foundation::os::Reservation& reservation, foundation::os::RootSetRef const& roots,
                              foundation::os::CommittedRange const& range) {
    return reservation.census(io, block, roots, range).is_ok();
}

}  // namespace

int main() { return 0; }
