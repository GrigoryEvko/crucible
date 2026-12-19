// An insert takes the proof that the caller gives up.  An insert of a named
// proof would leave the name with the caller, and a second insert of it would
// put the slab into a second heap.  So an insert of an lvalue does not
// compile.

#include <foundation/alloc/SlabHeap.h>

#include <utility>

void enter_named(::foundation::alloc::SlabHeap& heap, ::foundation::alloc::SlabView records,
                 ::foundation::alloc::DetachedSlab&& proof) noexcept;

void enter_named(::foundation::alloc::SlabHeap& heap, ::foundation::alloc::SlabView records,
                 ::foundation::alloc::DetachedSlab&& proof) noexcept {
    ::foundation::alloc::DetachedSlab named = std::move(proof);
    heap.insert(records, named);
    std::move(named).end("the fixture ends the proof");
}

int main() { return 0; }
