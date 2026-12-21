// A closure captures a HeapArray by reference and gives a View of it, and the
// code calls the closure at once.  The View names the block of the array, so the
// assignment of the array frees the block that the View reads.  The kind
// stale-borrow of the rule view-escape refuses the read after the assignment.

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

using Items = ::fixy::HeapArray<int>;

int main() {
    Items items = ::fixy::mint_heap_array<int>(::foundation::effects::testing::test().alloc,
                                               ::fixy::HeapCount<int>::constant<4>(), 7);
    auto view = [&items]() noexcept { return items.view(); }();
    items = Items{};
    return *view.get(0).expect("the view holds an element");
}
