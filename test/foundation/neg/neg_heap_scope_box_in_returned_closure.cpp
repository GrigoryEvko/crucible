// The body of a heap scope gives a closure that owns a box of the scope.  The type of
// a closure has no template argument, but the gate of the result reads its captures,
// so the box does not leave the scope inside the closure.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>

int main() {
    auto const kept =
        ::foundation::heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept {
            return [box = ::foundation::core::mint_box<int>(scope.place(), 7)]() noexcept { return *box; };
        });
    return kept();
}
