// A Ref of to() names an owner, and a move of the owner into a second local
// leaves the Ref on the moved-from source, as a Ref of a channel handle does
// after the move of the handle.  The owner is no linear class.  The kind
// stale-borrow of the rule view-escape refuses a read through the Ref after
// the move.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace fc = ::foundation::core;

int main() {
    fc::HeapArray<int> items =
        fc::mint_heap_array<int>(::foundation::effects::testing::test().alloc, fc::HeapCount<int>::constant<4>(), 7);
    auto const alias = fc::to(items);
    fc::HeapArray<int> const moved{std::move(items)};
    return static_cast<int>(alias->size() + moved.size());
}
