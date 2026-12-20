// The testing door of the raw doors takes a context that owns the Test
// capability, so the context of a background thread, which code that ships
// holds, does not reach a raw door.

#include <foundation/alloc/HeapState.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>

int main() {
    ::foundation::alloc::HeapState& heap = ::foundation::alloc::current_heap();
    static_cast<void>(::foundation::heap::RawHeap::allocate(::foundation::effects::testing::bg(), heap,
                                                            ::foundation::alloc::SizeClass::constant<1>()));
    return 0;
}
