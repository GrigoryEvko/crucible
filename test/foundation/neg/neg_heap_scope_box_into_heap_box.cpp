// A box of a heap scope goes into a Box of the heap, which names no scope and can move
// to another thread.  The place is a part of the type of a Box, and no conversion
// drops it.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>

int main() {
    return ::foundation::heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept {
        ::foundation::core::Box<int> const kept = ::foundation::core::mint_box<int>(scope.place(), 7);
        return *kept;
    });
}
