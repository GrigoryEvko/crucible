#pragma once

// The blocks of the cells that write only some of their bytes: the number of the
// address of a block, and the raw write of a part of it.
//
// Address
//   An UnwrittenBytes gives no address, because a read of its bytes has no value.
//   The cells need the number of the address alone, so they read the word that holds
//   it.  A block that the cell wrote shows at the start that this is the word.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/AlignedBytes.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_alloc_cells_process.h"
#include "bench_alloc_cells_table.h"

namespace alloc_cells {

using Unwritten = ::foundation::UnwrittenBytes<kNatural>;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[address-of-unwritten]: a block with some written bytes gives no address, and the cell counts its pages")
// The number of the address of the first byte of a block.
[[nodiscard]] inline std::uint64_t address_of(Unwritten const& block) noexcept {
    std::uint64_t address = 0;
    __builtin_memcpy(&address, static_cast<void const*>(&block), sizeof(address));
    return address;
}
// The number of the address of the first byte of a written block.
[[nodiscard]] inline std::uint64_t address_of(Block const& block) noexcept {
    return __builtin_bit_cast(std::uintptr_t, &*block.view().begin());
}
// Writes the first bytes of a block, at most all of them.
inline void write_first(Unwritten const& block, std::size_t bytes) noexcept {
    __builtin_memset(__builtin_bit_cast(void*, address_of(block)), 1, ::fixy::min(bytes, block.size()));
}
// Writes one byte at each step of a block.
inline void write_each(Unwritten const& block, std::size_t step) noexcept {
    for (std::size_t offset = 0; offset < block.size(); offset += step)
        *__builtin_bit_cast(std::uint8_t volatile*, address_of(block) + offset) = 1;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// Ends the program when the word that address_of reads is not the address.
inline void check_address() noexcept {
    Unwritten block = ::foundation::mint_aligned_bytes(kCtx.cap().alloc, block_bytes(kSmallBytes));
    std::uint64_t const address = address_of(block);
    if (address_of(std::move(block).fill(std::uint8_t{1})) != address)
        ::fixy::fatal("the first word of a block is not its address");
}

}  // namespace alloc_cells
