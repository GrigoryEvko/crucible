// The proof of a claim has a user-provided destructor and no copy, so no bit
// cast builds one out of the bytes of an owner entry, such as the entry of
// the sentinel.

#include <foundation/alloc/HeapState.h>

int main() {
    ::foundation::alloc::ClaimedHeap const claimed =
        __builtin_bit_cast(::foundation::alloc::ClaimedHeap, ::foundation::alloc::sentinel_heap_.self());
    static_cast<void>(claimed.owner());
    return 0;
}
