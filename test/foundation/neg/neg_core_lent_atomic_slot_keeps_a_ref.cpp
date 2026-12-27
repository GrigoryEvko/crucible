// The element door of a HeapArray lends no slot of atomic cells that can keep a
// borrow of a local of the arm.
//
// Violation: the slot holds a loan of a Cell.  The arm stores a loan of its own
// Cell through a second name of the slot, and a later read of the slot follows it.
//
// Expected diagnostic: the store twin of the door gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {
struct CellBrand final {};
struct Cell final {
    using brand_type = CellBrand;
    int value = 0;
};
using Loan = ::foundation::core::Ref<Cell const, CellBrand>;
struct Slot {
    ::foundation::core::Atomic<::foundation::core::Option<Loan>> kept{};
};
}  // namespace

int main() {
    ::foundation::core::HeapArray<Slot> table = ::foundation::core::mint_heap_array_with<Slot>(
        ::foundation::effects::testing::test().alloc, ::foundation::core::HeapCount<Slot>::constant<4>(),
        [](std::size_t) noexcept { return Slot{}; });
    table.with_element(
        1,
        [](Slot& slot) noexcept {
            Cell const local{7};
            Slot& second = slot;
            second.kept.store_release(::foundation::core::some(::foundation::core::to(local)));
        },
        [] noexcept {});
    return 0;
}
