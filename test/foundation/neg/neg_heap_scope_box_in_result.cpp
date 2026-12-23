// The body of a heap scope gives a box of the scope as its result.  The box ends with
// a push into the heap of the thread that ends it, and only the open scope keeps that
// heap on the thread.  So the mint refuses a result that names the brand of the scope.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>

int main() {
    auto const box =
        ::foundation::heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept {
            return ::foundation::core::mint_box<int>(scope.place(), 7);
        });
    return *box;
}
