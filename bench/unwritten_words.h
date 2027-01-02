#pragma once

// Words in a part of a block whose other bytes no code writes, for the benches of programs that leave their blocks empty.
//
//   address_of(block)               the number of the address of the first byte of a block
//   write_words(block, bytes, step) writes one word at each step of the first bytes of a block
//   read_word(block, offset)        the word at the offset, which write_words wrote
//   check_address()                 ends the program when address_of does not know the address of a block

#include <fixy/Core.h>
#include <foundation/AlignedBytes.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/Layout.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace bench_blocks {

// The alignment of each block that states no other one.
inline constexpr std::size_t kNatural = 16;

using Unwritten = ::foundation::UnwrittenBytes<kNatural>;
using Written = ::foundation::AlignedBytes<kNatural>;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[address-of-unwritten]: a block with no written byte gives no address, and a bench writes a part of it")
[[nodiscard]] inline std::uint64_t address_of(Unwritten const& block) noexcept {
    std::uint64_t address = 0;
    __builtin_memcpy(&address, static_cast<void const*>(&block), sizeof(address));
    return address;
}
[[nodiscard]] inline std::uint64_t address_of(Written const& block) noexcept {
    return __builtin_bit_cast(std::uintptr_t, &*block.view().begin());
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// Each block has 16 bytes or more, and its size is a whole count of words from there on.
inline void write_words(Unwritten const& block, std::size_t bytes, std::size_t step) noexcept {
    for (std::size_t offset = 0; offset + sizeof(std::uint64_t) <= bytes; offset += step)
        ::foundation::heap::RawHeap::write_first_word(::foundation::effects::testing::test(),
                                                      ::foundation::alloc::AddressWord{address_of(block) + offset}, 1);
}

[[nodiscard]] inline std::uint64_t read_word(Unwritten const& block, std::size_t offset) noexcept {
    return ::foundation::heap::RawHeap::read_first_word(::foundation::effects::testing::test(),
                                                        ::foundation::alloc::AddressWord{address_of(block) + offset});
}

inline void check_address() noexcept {
    Unwritten block = ::foundation::mint_aligned_bytes(
        ::foundation::effects::testing::test().alloc,
        ::fixy::BlockBytes<kNatural>::check(4096).expect("a page is the size of a block"));
    std::uint64_t const address = address_of(block);
    if (address_of(std::move(block).fill(std::uint8_t{1})) != address)
        ::fixy::fatal("the first word of a block is not its address");
}

}  // namespace bench_blocks
