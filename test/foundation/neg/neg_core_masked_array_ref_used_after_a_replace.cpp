// A Ref of the door ref_masked borrows the storage of its MaskedArray.
//
// Violation: another array takes the place of the storage, and the program then
// writes through the Ref, which names freed storage.
//
// Expected diagnostic: the rule view-escape of the quarantine plugin refuses the
// use of the Ref after the assignment of the array.

#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

namespace {
using Cell = ::foundation::core::Atomic<int>;

[[nodiscard]] ::foundation::core::MaskedArray<Cell> make_table() noexcept {
    return ::foundation::core::mint_masked_array<Cell>(::foundation::effects::testing::test().alloc,
                                                       ::foundation::core::MaskedCount::constant<4>());
}
}  // namespace

int main() {
    ::foundation::core::MaskedArray<Cell> table = make_table();
    auto const kept = table.ref_masked(1);
    table = make_table();
    kept->store_release(5);
    return 0;
}
