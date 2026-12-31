// The compile-time checks of foundation/core/ForeignBlock.h.

#include <foundation/core/ForeignBlock.h>

#include <cstddef>
#include <type_traits>

namespace foundation::core {

// The owner is one word, and it moves with no copy.
static_assert(sizeof(ForeignBlock) == sizeof(void*));
static_assert(!std::is_copy_constructible_v<ForeignBlock> && !std::is_copy_assignable_v<ForeignBlock>);
static_assert(std::is_nothrow_move_constructible_v<ForeignBlock> && std::is_nothrow_move_assignable_v<ForeignBlock>);
// Only the mint and the claim give a block.
static_assert(!std::is_default_constructible_v<ForeignBlock> && !std::is_constructible_v<ForeignBlock, void*>);

// The mint takes the capability of an allocation and a checked count.
static_assert(CanMintForeignBlock<Alloc> && !CanMintForeignBlock<int>);
static_assert(ForeignBlockBytes::kMostSlots == ::foundation::alloc::kMostLayoutObjects<std::uint8_t, 64>);

}  // namespace foundation::core
