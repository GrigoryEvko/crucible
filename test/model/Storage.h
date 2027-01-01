#pragma once

// The heap of one execution of the model checker.
//
// malloc and free of the program come here, so each execution gets the same blocks
// at the same addresses, and no block of an execution reaches the next one.  A free
// gives no block to a later malloc of the execution.  So the engine finds each access
// to a block after its free, and each access outside the blocks.  A block holds a
// pattern and not a zero, as the block of a real malloc can.

#include "ProgramMemory.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

// What an address of the heap is.
enum class BlockState : std::uint64_t {
    live,
    released,
    // The bytes before the first block, between two blocks and after the last one.
    outside,
};

class Storage final {
public:
    // Starts an execution with no block.  Complexity: linear in the bytes that the
    // last execution took.
    void reset() noexcept {
        fill_bytes(first_(), used_, kPattern);
        used_ = 0;
        count_ = 0;
    }

    // A block of size bytes at alignment, or no value when the execution has no room for
    // it.  alignment is a power of two.  Two blocks have a gap between them.
    [[nodiscard]] ::fixy::Option<Address> take(std::size_t size, std::size_t alignment) noexcept {
        std::size_t const step = ::fixy::max(alignment, kAlignment);
        std::size_t const start = (used_ + step) & ~(step - 1);
        if (count_ == kBlocks || step > kPage || size > kBytes || start > kBytes - size) return ::fixy::none;
        used_ = start + size;
        blocks_.set(index_of_(count_), Block{.start = start, .size = size});
        ++count_;
        return ::fixy::some(address_after(first_(), start));
    }

    // True for an address of the heap, also for one outside each block.
    [[nodiscard]] bool holds(Address address) const noexcept { return offset_of_(address) < kBytes; }

    // The state of the size bytes at address, which the heap holds.  Complexity:
    // logarithmic in the blocks.
    [[nodiscard]] BlockState state_of(Address address, std::size_t size) const noexcept {
        for (BlockIndex const place : place_of_(address)) {
            Block const& block = blocks_.at(place);
            if (offset_of_(address) + size > block.start + block.size) return BlockState::outside;
            return block.state;
        }
        return BlockState::outside;
    }

    // True when a block that the execution took has no release.  Complexity: linear in the blocks.
    [[nodiscard]] bool has_live_block() const noexcept {
        for (std::size_t place = 0; place < count_; ++place)
            if (blocks_.at(index_of_(place)).state == BlockState::live) return true;
        return false;
    }

    // Releases the block that starts at address, and gives its size.  No value for an
    // address that starts no live block.
    [[nodiscard]] ::fixy::Option<std::size_t> release(Address address) noexcept {
        for (BlockIndex const place : place_of_(address)) {
            Block block = blocks_.at(place);
            if (block.start != offset_of_(address) || block.state == BlockState::released) return ::fixy::none;
            block.state = BlockState::released;
            blocks_.set(place, block);
            return ::fixy::some(std::size_t{block.size});
        }
        return ::fixy::none;
    }

private:
    static constexpr std::size_t kBytes = std::size_t{1} << 20U;
    static constexpr std::size_t kBlocks = 1024;
    static constexpr std::size_t kPage = 4096;
    static constexpr std::size_t kAlignment = 16;
    static constexpr int kPattern = 0xA5;
    using BlockIndex = ::fixy::Index<kBlocks>;

    struct Block final {
        std::size_t start = 0;
        std::size_t size = 0;
        BlockState state = BlockState::live;
    };

    [[nodiscard]] static BlockIndex index_of_(std::size_t place) noexcept {
        return BlockIndex::check(place).expect("a block has a place in the table");
    }
    [[nodiscard]] Address first_() const noexcept { return address_of_object(bytes_); }
    // The offset wraps for an address before the heap, so it is then no offset of it.
    [[nodiscard]] std::uint64_t offset_of_(Address address) const noexcept {
        return ::fixy::wrapping_sub(address.raw(), first_().raw());
    }
    // The last block that starts at address or before it.  The blocks stand in the order
    // of their starts.
    [[nodiscard]] ::fixy::Option<BlockIndex> place_of_(Address address) const noexcept {
        std::uint64_t const offset = offset_of_(address);
        std::size_t first = 0;
        std::size_t end = count_;
        while (first < end) {
            std::size_t const middle = first + (end - first) / 2;
            if (blocks_.at(index_of_(middle)).start <= offset)
                first = middle + 1;
            else
                end = middle;
        }
        if (first == 0) return ::fixy::none;
        return ::fixy::some(index_of_(first - 1));
    }

    alignas(kPage)::fixy::FixedArray<std::uint8_t, kBytes> bytes_{};
    ::fixy::FixedArray<Block, kBlocks> blocks_{};
    std::size_t count_ = 0;
    // The first reset fills each byte.
    std::size_t used_ = kBytes;
};

}  // namespace crucible::test::model
