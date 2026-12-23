// A raw take of the heap with a count of bytes and an alignment.  The raw doors take
// private types that only StorageDoor names, so storage comes only from a take that asks
// for the token of a place.

#include <foundation/core/Heap.h>

int main() {
    void* const storage = ::foundation::core::detail::heap_take_words_(64, 8);
    return storage == nullptr ? 1 : 0;
}
