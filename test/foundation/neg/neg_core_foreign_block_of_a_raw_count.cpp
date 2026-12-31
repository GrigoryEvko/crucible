// The mint of a ForeignBlock takes a checked count of bytes, so a raw number, which can be zero or past each layout,
// does not reach the allocator.

#include <foundation/core/ForeignBlock.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

int main() {
    auto const block =
        ::foundation::core::try_mint_foreign_block(::foundation::effects::testing::test().alloc, std::size_t{100});
    return static_cast<int>(block.is_none());
}
