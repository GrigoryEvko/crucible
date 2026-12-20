// A block owes its consume, and the release of its scope is its one
// consumer.  So the drop door does not end a block: a dropped block would
// leave the heap with a block that it counts as given out.

#include <foundation/Linear.h>
#include <foundation/alloc/Layout.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>

#include <utility>

int main() {
    auto const context = ::foundation::effects::testing::test();
    return ::foundation::heap::mint_heap_scope(context.alloc, [](auto& scope) noexcept {
        auto block = scope.template allocate<::foundation::alloc::SizeClass::constant<1>()>();
        ::foundation::linear::drop(std::move(block));
        return 0;
    });
}
