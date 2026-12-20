// The raw allocation of a heap gives a word that no block type proves, so
// code outside the door of a HeapScope and the testing door does not reach
// it.

#include <foundation/alloc/HeapState.h>

int main() {
    ::foundation::alloc::HeapState& heap = ::foundation::alloc::current_heap();
    static_cast<void>(heap.allocate(::foundation::alloc::SizeClass::constant<1>()));
    return 0;
}
