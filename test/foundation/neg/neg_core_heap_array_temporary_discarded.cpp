// Negative-compile test.  This file must fail to compile.
//
// A HeapArray is linear when its element is linear, and each of its
// constructors is [[nodiscard]], so an expression statement that builds a
// HeapArray and drops it is a compile error, as for each marked linear class.
//
// Expected diagnostic: ignoring the return value of the constructor of
// HeapArray, declared with the attribute nodiscard.

#include <foundation/core/Array.h>

int main() {
    ::foundation::core::HeapArray<int>{};
    return 0;
}
