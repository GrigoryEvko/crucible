// A callee takes a unique Ref of an array by a forwarding reference, and it
// replaces the array through the Ref, which frees the elements.  The caller
// reads a View of the elements that it took before the call.  The kind
// stale-borrow of the rule view-escape refuses the read after the call.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

namespace {

using Items = fc::HeapArray<int>;
using View = fc::View<int const>;

template <class Borrow>
void reset_through(Borrow&& ref) noexcept {
    *ref = Items{};
}

}  // namespace

int main() {
    Items items =
        fc::mint_heap_array<int>(::foundation::effects::testing::test().alloc, fc::HeapCount<int>::constant<4>(), 7);
    View const view = items.view();
    reset_through(fc::to(items));
    return *view.get(0).expect("the view holds an element");
}
