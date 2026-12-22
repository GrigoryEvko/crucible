// A copy of a run of arrays of pointers.  The rule of the byte doors reads the
// element of an array of the base, so the array is a borrow as its pointers are.

#include <foundation/core/Array.h>

using FourPointers = ::foundation::core::FixedArray<int*, 4>;

inline void copy_arrays(::foundation::core::View<FourPointers> target,
                        ::foundation::core::View<FourPointers const> source) {
    ::foundation::core::copy(target, source);
}

int main() {}
