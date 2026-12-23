// A thread_local object of the generic body of a heap scope keeps a box of one call.
// The object ends at the end of its thread, after the scope ended and after the heap
// left the thread, so the box would push its block into a different heap.  The rule
// brand-escape refuses each object of static or thread storage duration that holds a
// scope brand, and the rule view-escape refuses one that holds a borrow of a frame.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>

namespace {

struct KeepsBox final {
    template <class Brand>
    int operator()(::foundation::heap::HeapScope<Brand>& scope) const noexcept {
        thread_local auto const kept = ::foundation::core::mint_box<int>(scope.place(), 7);
        return *kept;
    }
};

}  // namespace

int main() { return ::foundation::heap::mint_heap_scope(::foundation::effects::testing::test().alloc, KeepsBox{}); }
