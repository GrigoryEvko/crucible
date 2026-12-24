// The compile-time checks of foundation/alloc/ReturnedBlocks.h.

#include <foundation/alloc/ReturnedBlocks.h>

#include <foundation/alloc/Layout.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/core/Choice.h>
#include <foundation/reflect/ZeroImage.h>

#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// The word of a returned block fits the least block, which has 16 bytes, and the
// word none is the word of zero bits.
static_assert(sizeof(ReturnedBlock) == 8 && alignof(ReturnedBlock) == 8);
static_assert(std::is_trivially_copyable_v<ReturnedBlock> && ::foundation::reflect::ZeroImage<ReturnedBlock>);
static_assert(ReturnedBlock{}.is_none() && ReturnedBlock{}.size_class().is_none());
static_assert(slot_bytes(SizeClass::constant<1>()).raw() == std::size_t{1} << kLeastSlotShift);

// The word keeps the address and the class of a block, for the first and the last
// class and for an address with each bit that an address of a window can have.
namespace returned_block_check {
[[nodiscard]] consteval bool keeps(std::uint64_t address, SizeClass size_class) {
    ReturnedBlock const word{AddressWord{address}, size_class};
    return !word.is_none() && word.block() == AddressWord{address}
        && word.size_class() == core::Option<SizeClass>::some(size_class);
}
}  // namespace returned_block_check
static_assert(returned_block_check::keeps(0x10, SizeClass::constant<1>()));
static_assert(returned_block_check::keeps(0x00FFFFFFFFFFFFF0, SizeClass::constant<64>()));
static_assert(returned_block_check::keeps(0x00007F1234567890, SizeClass::constant<20>()));

// A link gives the block that it names, and the end of a list gives none.  The word
// of the end is not zero, so a zero in a freed block is no end.
static_assert(sizeof(BlockLink) == 8 && std::is_trivially_copyable_v<BlockLink>);
static_assert(BlockLink{ReturnedBlock{}}.block_before().is_none());
static_assert(BlockLink{ReturnedBlock{AddressWord{0x10}, SizeClass::constant<64>()}}.block_before()
              == ReturnedBlock{AddressWord{0x10}, SizeClass::constant<64>()});
static_assert(__builtin_bit_cast(std::uint64_t, BlockLink{ReturnedBlock{}}) != 0);
static_assert(!std::is_default_constructible_v<BlockLink> && !std::is_constructible_v<BlockLink, std::uint64_t>);

// No plain number is a word of a block, and a list stays at its place.
static_assert(!std::is_constructible_v<ReturnedBlock, std::uint64_t>);
static_assert(!std::is_copy_constructible_v<ReturnedBlocks> && !std::is_move_constructible_v<ReturnedBlocks>);

}  // namespace foundation::alloc
