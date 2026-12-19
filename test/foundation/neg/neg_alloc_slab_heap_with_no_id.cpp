// A slab heap writes its id into the heap mark of each slab that it holds,
// and a remove reads the mark against the id.  A heap with no id would mark
// its slabs none, so the record mint would prove them detached and a second
// heap would take them.  A heap has no default constructor.

#include <foundation/alloc/SlabHeap.h>

int main() {
    ::foundation::alloc::SlabHeap const heap{};
    return heap.is_empty() ? 0 : 1;
}
