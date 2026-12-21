// A helper takes a closure by value and gives the result of its call.  The
// closure captures a HeapArray by reference and gives a View of it, so the View
// names the block of the array, and the assignment of the array frees that
// block.  The kind stale-borrow of the rule view-escape refuses the read after
// the assignment.

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

namespace {

using Items = ::fixy::HeapArray<int>;

template <class Body>
[[nodiscard]] auto call_by_value(Body body) noexcept {
    return body();
}

}  // namespace

int main() {
    Items items = ::fixy::mint_heap_array<int>(::foundation::effects::testing::test().alloc,
                                               ::fixy::HeapCount<int>::constant<4>(), 7);
    auto view = call_by_value([&items]() noexcept { return items.view(); });
    items = Items{};
    return *view.get(0).expect("the view holds an element");
}
