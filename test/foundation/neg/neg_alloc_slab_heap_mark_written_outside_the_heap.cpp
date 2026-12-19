// Only SlabHeap writes the mark of a slab record.  A write of none by other
// code would let the record mint prove a slab of a heap detached, so the slab
// would enter a second heap.  The setter of the mark is private.

#include <foundation/alloc/Metadata.h>

void clear_mark(::foundation::alloc::SlabMeta& meta) noexcept;

void clear_mark(::foundation::alloc::SlabMeta& meta) noexcept {
    meta.set_heap_mark(::foundation::alloc::SlabHeapId::none);
}

int main() { return 0; }
