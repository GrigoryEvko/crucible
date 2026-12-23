// A heap scope opens inside another one, and its body moves a box of the inner scope
// into a box of the outer one.  Each scope has the brand of its call site, so the two
// boxes have two types, and no box of the inner scope outlives it.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>

int main() {
    auto const context = ::foundation::effects::testing::test();
    return ::foundation::heap::mint_heap_scope(context.alloc, [&context](auto& outer) noexcept {
        auto kept = ::foundation::core::mint_box<int>(outer.place(), 7);
        return ::foundation::heap::mint_heap_scope(context.alloc, [&kept](auto& inner) noexcept {
            kept = ::foundation::core::mint_box<int>(inner.place(), 8);
            return *kept;
        });
    });
}
