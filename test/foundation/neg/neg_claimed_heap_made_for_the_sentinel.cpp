// Only the test of the owner entry of a heap makes the proof of its claim, so
// a proof that names the entry of the sentinel, which a chunk path would take,
// does not compile.

#include <foundation/alloc/HeapState.h>

int main() {
    ::foundation::alloc::ClaimedHeap const claimed{::foundation::alloc::sentinel_heap_.self()};
    static_cast<void>(claimed.owner());
    return 0;
}
