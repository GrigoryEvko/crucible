// Negative compile test.  This file must fail to compile.
//
// zeroize_bytes writes the bytes of its object with a memset, a plain store.  A load
// of another thread from an Atomic is then a data race with it, so zeroize_bytes
// refuses the Atomic (HoldsSharedCell of foundation/core/ByteFacts.h).

#include <foundation/core/Atomic.h>
#include <foundation/core/Zeroize.h>

int main() {
    ::foundation::core::Atomic<unsigned> cell{3};
    ::foundation::core::zeroize_bytes(cell);
    return 0;
}
