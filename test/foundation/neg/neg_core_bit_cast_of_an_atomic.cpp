// Negative compile test.  This file must fail to compile.
//
// GCC calls a class that deletes each copy trivially copyable, so a bit_cast could
// read the word of an Atomic with a plain load beside the store of another thread.
// bit_cast refuses a type that holds a cell of threads (HoldsSharedCell of
// foundation/core/ByteFacts.h).

#include <foundation/core/Atomic.h>
#include <foundation/core/Scalar.h>

int main() {
    ::foundation::core::Atomic<unsigned> const cell{3};
    return ::foundation::core::bit_cast<unsigned>(cell) == 3 ? 0 : 1;
}
