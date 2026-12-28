// A child of a fork reads the word of the look as wiped.  A heap that kept this
// word as seen would find no difference at its next slow path, and the child
// would run with no repair.  So only a live word becomes the word that a heap
// saw, and the wiped one does not compile.

#include <foundation/alloc/Purge.h>

int main() {
    ::foundation::alloc::SeenLook seen{};
    seen = ::foundation::alloc::LookWord{};
    static_cast<void>(seen);
    return 0;
}
