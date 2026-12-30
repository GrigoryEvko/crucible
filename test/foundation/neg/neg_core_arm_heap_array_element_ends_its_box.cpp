// The receiver of a borrow match stands behind the operator-> of a Box, and the
// arm captures the Box and ends it.  The match would read the receiver after
// the arm.  The Box holds an array of the type of the receiver, so the arm
// reaches a writer of the receiver, and the arm door call_arm refuses it.  The
// kind stale-borrow of the rule view-escape refuses the call too, because the Box
// keeps the storage of the array that the door lends.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace fc = ::foundation::core;

struct Block {
    fc::HeapArray<int> array{};
};

int main() {
    fc::Box<Block> box = fc::mint_box<Block>(::foundation::effects::testing::test().alloc);
    fc::HeapArray<int> const& held = box->array;
    int read = 0;
    held.with_element(
        0,
        [&box, &read](int const& element) noexcept {
            fc::Box<Block> const taken{std::move(box)};
            static_cast<void>(taken);
            read = element;
        },
        [] noexcept {});
    return read;
}
