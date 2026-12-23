// A CallRef erases the type of a closure that owns a box of a heap scope.  The type of
// the CallRef names no scope, so no gate would see the box behind it.  The erase door
// refuses each callable whose type holds a scope brand.

#include <foundation/core/CallRef.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>

int main() {
    return ::foundation::heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept {
        auto const reads = [box = ::foundation::core::mint_box<int>(scope.place(), 7)]() noexcept { return *box; };
        ::foundation::core::CallRef<int() noexcept> const erased{reads};
        return erased();
    });
}
