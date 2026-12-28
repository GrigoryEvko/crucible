// Negative compile test.  This file must fail to compile.
//
// The View that bytes gives reads the bytes of its object with plain loads.  A store
// of another thread to an Atomic is then a data race with each read of the View, so
// bytes refuses the Atomic (HoldsSharedCell of foundation/core/ByteFacts.h).

#include <foundation/core/Algorithms.h>
#include <foundation/core/Atomic.h>

int main() {
    ::foundation::core::Atomic<unsigned> const cell{3};
    return ::foundation::core::bytes(cell).size() == sizeof(unsigned) ? 0 : 1;
}
