// The door ref_masked of a MaskedArray gives a Ref only of an element that two
// threads can write at the same time.
//
// Violation: the element is a plain int.  A second Ref of it can name the same
// element, so two writers of a plain int would exist.
//
// Expected diagnostic: the refused twin of ref_masked names the value doors.

#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

int main() {
    ::foundation::core::MaskedArray<int> array = ::foundation::core::mint_masked_array<int>(
        ::foundation::effects::testing::test().alloc, ::foundation::core::MaskedCount::constant<4>());
    *array.ref_masked(1) = 5;
    return 0;
}
