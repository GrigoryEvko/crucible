#pragma once

// A block of the heap for foreign code that keeps only the address of the block, such as the hook of PyTorch for the
// memory of its tensors.
//
//   ForeignAddress                       the address of a block, as a word that foreign code keeps
//   try_mint_foreign_block(alloc, bytes) a block at 64 bytes of alignment, or none when the host refuses its storage.
//                                        Its bytes hold no value
//   block.address()                      the address of its first byte
//   std::move(block).release_to_address()
//                                        gives the block to foreign code, and the ForeignBlock is then empty
//   claim_foreign_block(address)         takes the block back from foreign code, or gives none for a block of another
//                                        allocator and for the address 0
//
// Give
//   The end of a ForeignBlock gives the storage back by its address alone, on each thread.  The allocator knows the bytes
//   of each such block (the blocks of an address of foundation/alloc/AmbientBlock.h), so foreign code keeps no count, and
//   no wrong count reaches the allocator.
//
// Foreign code
//   Between release_to_address and the claim, no type of the base holds the block.  So the foreign code owns it: it gives the
//   address back one time, and it reads no byte after that.  The allocator ends the process for an address that names no
//   block, where it can see that.  A second give of one address can reach a later owner, as with each allocator.
//   Foreign code can mix the blocks of two allocators, as oneDNN does: it frees each buffer through the allocator that
//   PyTorch has at that time.  So the claim answers which blocks are of this heap, and the caller gives each other one to
//   its own allocator.
//
// A block has no copy.  A move leaves its source empty.

#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Heap.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Values.h>

#include <cstdint>
#include <utility>

namespace foundation::core {

enum class ForeignAddress : std::uint64_t {
};

// The bytes of a ForeignBlock: 1 to the most bytes of a layout at 64 bytes of alignment.
using ForeignBlockBytes = ::foundation::alloc::BlockBytes<detail::kAddressBlockAlignment>;

// The token of try_mint_foreign_block: the capability of an allocation.
template <class Marker>
concept CanMintForeignBlock = AllocationCapability<Marker>;

class ForeignBlock;

namespace detail {

// The door of a ForeignBlock to the raw doors of a block that goes back by its address alone (foundation/core/Heap.h).
class ForeignBlockDoor final : ::foundation::NoObject<ForeignBlockDoor> {
    friend class ::foundation::core::ForeignBlock;

    [[nodiscard]] CRUCIBLE_INLINE static void* try_take_(ByteCount bytes) noexcept {
        return heap_try_take_of_address_(RawDoorWords::Bytes{bytes.raw()});
    }
    [[= ::foundation::core::free_door{}]] CRUCIBLE_INLINE static void give_(void* storage) noexcept {
        heap_release_address_(storage);
    }
    [[nodiscard]] CRUCIBLE_INLINE static bool holds_(void const* storage) noexcept {
        return heap_holds_address_(storage);
    }
};

}  // namespace detail

class [[nodiscard]][[= ::foundation::lifetime::no_start_over_bytes{}]] ForeignBlock final {
public:
    constexpr ForeignBlock(ForeignBlock&& other) noexcept
        : storage_{::foundation::core::exchange(other.storage_, nullptr)} {}
    constexpr ForeignBlock& operator=(ForeignBlock&& other) noexcept {
        void* const taken = ::foundation::core::exchange(other.storage_, nullptr);
        void* const given = ::foundation::core::exchange(storage_, taken);
        if (given != nullptr) detail::ForeignBlockDoor::give_(given);
        return *this;
    }
    ForeignBlock(ForeignBlock const&) = delete("a copy would give one block back two times");
    ForeignBlock& operator=(ForeignBlock const&) = delete("a copy would give one block back two times");
    constexpr ~ForeignBlock() {
        if (storage_ != nullptr) detail::ForeignBlockDoor::give_(storage_);
    }

    [[nodiscard]] constexpr bool is_empty() const noexcept { return storage_ == nullptr; }

    // The address, or 0 for the empty block.
    [[nodiscard]] ForeignAddress address() const noexcept { return __builtin_bit_cast(ForeignAddress, storage_); }

    [[nodiscard]] ForeignAddress release_to_address() && noexcept {
        void* const storage = ::foundation::core::exchange(storage_, nullptr);
        return __builtin_bit_cast(ForeignAddress, storage);
    }
    void release_to_address() const& = delete("foreign code then owns the block: release an rvalue, such as "
                                              "std::move(block)");

private:
    // The class is not complete here, so the friends name no Option of it.
    template <class Marker>
        requires CanMintForeignBlock<Marker>
    friend auto try_mint_foreign_block(Marker allocation, ForeignBlockBytes bytes) noexcept;
    friend auto claim_foreign_block(ForeignAddress address) noexcept;

    constexpr explicit ForeignBlock(void* storage) noexcept : storage_{storage} {}

    // A new block, or the empty one for a refusal.
    [[nodiscard]] static ForeignBlock take_(ForeignBlockBytes bytes) noexcept {
        return ForeignBlock{detail::ForeignBlockDoor::try_take_(ForeignBlockBytes::bytes_of(bytes.elements()))};
    }
    // The block of an address, or the empty one for an address that this heap does not have.
    [[nodiscard]] static ForeignBlock at_(ForeignAddress address) noexcept {
        void* const storage = __builtin_bit_cast(void*, address);
        bool const is_held = storage != nullptr && detail::ForeignBlockDoor::holds_(storage);
        return ForeignBlock{is_held ? storage : nullptr};
    }
    // The Option of a block, with none for the empty one.
    template <class Block>
    [[nodiscard]] static auto some_or_none_(Block block) noexcept {
        if (block.is_empty()) [[unlikely]] {
            return Option<Block>{none};
        }
        return Option<Block>::some(std::move(block));
    }

    void* storage_ = nullptr;
};

// The one door to a new block, as an Option of it.  Complexity: one allocation, and no write of a byte of it.
template <class Marker>
    requires CanMintForeignBlock<Marker>
[[nodiscard]] auto try_mint_foreign_block(Marker /*allocation*/, ForeignBlockBytes bytes) noexcept {
    return ForeignBlock::some_or_none_(ForeignBlock::take_(bytes));
}

// The block of an address that foreign code gives back, as an Option of it: none for a live block of another allocator
// and for the address 0.  The foreign code gives each address one time.  Complexity: O(1).
[[nodiscard]] inline auto claim_foreign_block(ForeignAddress address) noexcept {
    return ForeignBlock::some_or_none_(ForeignBlock::at_(address));
}

}  // namespace foundation::core
