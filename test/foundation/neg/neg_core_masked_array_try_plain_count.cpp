// The mask of a MaskedArray keeps a key below a count that is a power of two.  So
// try_mint_masked_array refuses a plain count of elements, and its twin names the
// check that gives a MaskedCount.

#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

int main() {
    auto taken = ::foundation::core::try_mint_masked_array<int>(::foundation::effects::testing::test().alloc,
                                                                ::foundation::core::ElementCount{12});
    return taken.is_ok() ? 0 : 1;
}
