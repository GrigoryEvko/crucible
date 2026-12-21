// A member function stores a View of its argument into a member of its cursor,
// and its parameter carries no mark.  The body of the member function shows the
// store, so the cursor borrows the array.  The kind stale-borrow of the rule
// view-escape refuses a read of the cursor after an assignment of the array,
// which frees the storage that the View names.

#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

using Items = fc::HeapArray<int>;

class Cursor {
public:
    void start(Items const& items) noexcept { view_ = items.view(); }

    [[nodiscard]] int sum() const noexcept {
        int total = 0;
        for (int const value : view_) {
            total += value;
        }
        return total;
    }

private:
    fc::View<int const> view_{};
};

int main() {
    Cursor cursor{};
    Items items =
        fc::mint_heap_array<int>(::foundation::effects::testing::test().alloc, fc::HeapCount<int>::constant<4>(), 7);
    cursor.start(items);
    items = Items{};
    return cursor.sum() == 28 ? 0 : 1;
}
