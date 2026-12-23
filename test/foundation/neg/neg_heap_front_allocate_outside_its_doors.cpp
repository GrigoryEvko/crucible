// The raw allocation of a heap gives a word that no block type proves, so
// code outside the door of a HeapScope, the door of the ambient blocks and the
// testing door does not reach it, although each unit can read the front of its
// thread.

#include <foundation/alloc/HeapFront.h>
#include <foundation/alloc/Layout.h>

int main() {
    ::foundation::alloc::HeapFront& front = ::foundation::alloc::current_front();
    static_cast<void>(front.allocate(::foundation::alloc::SizeClass::constant<1>()));
    return 0;
}
