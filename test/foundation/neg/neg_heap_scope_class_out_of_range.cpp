// The doors of a scope take only a class of the heap, 1 to 64.  The number 65
// names no class, so its constant does not compile, and no allocation of it
// either.

#include <foundation/alloc/Layout.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>

#include <utility>

int main() {
    auto const context = ::foundation::effects::testing::test();
    return ::foundation::heap::mint_heap_scope(context.alloc, [](auto& scope) noexcept {
        auto block = scope.template allocate<::foundation::alloc::SizeClass::constant<65>()>();
        scope.release(std::move(block));
        return 0;
    });
}
