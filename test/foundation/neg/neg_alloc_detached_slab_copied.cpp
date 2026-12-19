// A proof that a slab is in no heap enters one heap.  A copy would give a
// second proof of the same slab, and two inserts would put the slab into two
// heaps.  So a proof does not copy.

#include <foundation/alloc/SlabHeap.h>

#include <utility>

void enter_two(::foundation::alloc::SlabHeap& first, ::foundation::alloc::SlabHeap& second,
               ::foundation::alloc::SlabView records, ::foundation::alloc::DetachedSlab&& proof) noexcept;

void enter_two(::foundation::alloc::SlabHeap& first, ::foundation::alloc::SlabHeap& second,
               ::foundation::alloc::SlabView records, ::foundation::alloc::DetachedSlab&& proof) noexcept {
    ::foundation::alloc::DetachedSlab copy = proof;
    first.insert(records, std::move(proof));
    second.insert(records, std::move(copy));
}

int main() { return 0; }
