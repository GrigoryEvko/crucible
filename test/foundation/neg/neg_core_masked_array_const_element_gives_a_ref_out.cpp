// The element door with_masked of a const MaskedArray refuses a body that
// gives a Ref of the element that the door lends to read.
//
// Violation: the body returns a Ref of the element.  The Ref would outlive
// the frame, and a later write of the array could end the element.
//
// Expected diagnostic: BorrowsOnlyFromCalls of foundation/core/Choice.h refuses the
// result, which holds an address.  Thus the call finds no door with_masked.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

int main() {
    core::MaskedArray<int> const values =
        core::mint_masked_array<int>(::foundation::effects::testing::test().alloc, core::MaskedCount::constant<4>());
    auto const kept = values.with_masked(std::uint64_t{1},
                                         [](int const& value) noexcept { return core::erase_brand(core::to(value)); });
    return *kept;
}
