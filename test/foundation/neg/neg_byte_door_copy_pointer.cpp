// A copy of a run of pointers.  Each pointer is a borrow of an object, and a
// copy of its bytes is a second borrow with no tie to the owner of the object.

#include <foundation/core/Region.h>

inline void copy_pointers(::foundation::core::View<int*> target, ::foundation::core::View<int* const> source) {
    ::foundation::core::copy(target, source);
}

int main() {}
