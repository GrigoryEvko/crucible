// A slab heap is the one root of its tree.  A copy would give two roots of
// one tree with one id, so an insert into the copy and a remove from the
// original would each change links that the other reads.  A heap does not
// copy.

#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/SlabHeap.h>

int main() {
    ::foundation::alloc::SlabHeap const heap{::foundation::alloc::kEmptySmallHeap};
    ::foundation::alloc::SlabHeap const copy = heap;
    return copy.is_empty() ? 0 : 1;
}
