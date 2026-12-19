// Only the doors of SlabHeap make the proof that a slab is in no heap: a pop,
// a remove, and the record mint, which reads the mark of the record.  A proof
// from a Built would let the lone root of one heap enter a second heap, so one
// slab would sit in two heaps.  No Built converts to a proof.

#include <foundation/alloc/SlabHeap.h>

void forge(::foundation::alloc::SlabHeap& heap, ::foundation::alloc::SlabView records,
           ::foundation::alloc::SlabBuilt slab) noexcept;

void forge(::foundation::alloc::SlabHeap& heap, ::foundation::alloc::SlabView records,
           ::foundation::alloc::SlabBuilt slab) noexcept {
    heap.insert(records, ::foundation::alloc::DetachedSlab{slab});
}

int main() { return 0; }
