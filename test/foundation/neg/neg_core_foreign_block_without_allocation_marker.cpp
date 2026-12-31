// The mint of a ForeignBlock takes the allocation capability first, so the allocation shows at its call.  A different
// capability tag fails the gate.

#include <foundation/core/ForeignBlock.h>
#include <foundation/effects/Effect.h>

int main() {
    auto const block = ::foundation::core::try_mint_foreign_block(
        ::foundation::effects::testing::test().io, ::foundation::core::ForeignBlockBytes::constant<100>());
    return static_cast<int>(block.is_none());
}
