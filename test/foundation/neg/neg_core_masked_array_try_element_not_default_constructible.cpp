// try_mint_masked_array builds each element with its default constructor, as
// mint_masked_array does.  An element that has no default constructor fails the
// gate.

#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

struct NoDefault {
    int value = 0;
    explicit NoDefault(int initial) noexcept : value{initial} {}
};

int main() {
    auto taken = ::foundation::core::try_mint_masked_array<NoDefault>(::foundation::effects::testing::test().alloc,
                                                                      ::foundation::core::MaskedCount::constant<4>());
    return taken.is_ok() ? 0 : 1;
}
