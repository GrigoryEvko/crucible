#pragma once

// The freed blocks that go home to a heap with no envelope.
//
//   ReturnedBlock              the address and the class of one freed block, or
//                              none, in one word
//   BlockLink                  the word that a push writes into a freed block: the
//                              block before it, or the end of the list
//   link.block_before()        the block that the link names, or none at the end
//   ReturnedBlocks             the list: the word of the block that came last
//   list.push(newest, write_link)
//                              puts a block, or a run of blocks that link each
//                              other, onto the list, on any thread.  write_link
//                              writes the link into the oldest block of the run
//   list.take_all()            the whole list, on the thread of the owner
//
// Why a list with no envelope
//   A release has no way to give an error, so it needs a way home that takes no
//   memory.  The envelope table has a fixed count, and an owner that sleeps
//   gives no envelope back.  With no envelope left, the freed block itself holds
//   the link: each block has 16 bytes or more, and no owner of the base reads it
//   any more.
//
// Push and take
//   A push writes the word of the list into the block, and then it swaps the
//   word of the list for the word of the block.  When a different push came
//   first, it writes the block again and tries again.  So each block is on the
//   list whole or not at all, and a fork finds no push that is half done.
//   A run of blocks takes one swap too.  The thread links the blocks to each other
//   first, while no other thread can see them, and the push links the oldest one.
//   The owner takes the whole list with one exchange.  No thread takes a single
//   block, so a block that comes back between two reads of a push does no harm.
//   The swap has release order and the exchange has acquire order, so the owner
//   reads the link in each block after the thread that freed it wrote it.
//
// A link in a freed block
//   A write after a release can change the link of a block on the list.  So the
//   link is a type of its own, and only its decode gives the next block.
//     - The end of the list is a word that no block has and that is not zero.  So
//       a write of zero, such as the clear of an object, does not end the walk in
//       silence.  It ends the process, and so does a byte that names no class.
//     - The owner checks the window, the chunk, the class and the slot of each
//       block before it reads the link in it (HeapState::give_back_returned_ of
//       foundation/alloc/HeapState.h).
//     - A block that came two times makes a circle.  The walk frees its slot at
//       the first visit, so the second visit finds a free slot and ends the
//       process.
//   The link takes the first 8 bytes of the block, and a push writes no other byte.
//   A block on the list is a taken slot, so its chunk does not go back to the source,
//   which poisons it.  A build with AddressSanitizer or ThreadSanitizer takes the
//   blocks of the owners of the base from the allocator of the sanitizer
//   (cmake/HeapDoor.cmake), so it finds a use after a release with no list between.
//   In each other build, no poison is on a freed slot, and the link finds one more
//   case: a write to those 8 bytes.
//
// The programs of test/model/test_model_returned_blocks.cpp search the list, and
// they weaken each order of this file.  This header is in the layer
// F0_primitives of utils/rule-table.txt.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/PackedWord.h>

#include <cstdint>

namespace foundation::alloc {

// The fields of the word of a returned block: the class in the bits 0 to 7, and
// the address in units of the least slot in the bits 8 to 63.
struct ReturnedClassField final {};
struct ReturnedPlaceField final {};
using ReturnedBlockWord =
    ::foundation::core::PackedWord<std::uint64_t, ::foundation::core::BitField<ReturnedClassField, 8>,
                                   ::foundation::core::BitField<ReturnedPlaceField, 56>>;

// The shift from an address to a unit of the least slot, which is 16 bytes.
inline constexpr std::uint32_t kLeastSlotShift = 4;

namespace detail {

// The fatal text of a raw release of an address that starts no slot.
[[noreturn]] CRUCIBLE_COLD inline void die_inside_slot_(AddressWord block, SizeClass size_class) noexcept {
    ::foundation::core::fatal("foundation: a release gave the address {}, which is not the first byte of a slot of the "
                              "class {}",
                              static_cast<std::uint64_t>(block), std::uint32_t{size_class.number});
}

}  // namespace detail

// The address of one freed block with its class, or none: the word of zero bits.  It
// is a pair of values and proves nothing about the block.  The owner checks each one
// before it uses the block.
class ReturnedBlock final {
public:
    // The word none.
    constexpr ReturnedBlock() noexcept = default;

    // The word of a block.  The block is the first byte of a slot of the window, so
    // it is a whole count of the least slot, and it has no tag byte.  The word has no
    // place for the low bits of an address, so an address with one of them ends the
    // process here.
    constexpr ReturnedBlock(AddressWord block, SizeClass size_class) noexcept {
        if ((static_cast<std::uint64_t>(block) & ((std::uint64_t{1} << kLeastSlotShift) - 1)) != 0) [[unlikely]] {
            detail::die_inside_slot_(block, size_class);
        }
        word_ = ReturnedBlockWord{}
                    .with_fitting<ReturnedClassField>(size_class.number)
                    .with<ReturnedPlaceField>(static_cast<std::uint64_t>(block) >> kLeastSlotShift)
                    .expect("an address of the window lies below 2^60");
    }

    // The block of a word that a link held (block_before of BlockLink).
    constexpr explicit ReturnedBlock(ReturnedBlockWord word) noexcept : word_{word} {}

    [[nodiscard]] constexpr ReturnedBlockWord word() const noexcept { return word_; }

    [[nodiscard]] constexpr bool is_none() const noexcept { return word_.bits() == 0; }

    // The address of the block.
    [[nodiscard]] constexpr AddressWord block() const noexcept {
        return AddressWord{word_.template get<ReturnedPlaceField>() << kLeastSlotShift};
    }

    // The class of the block, or none for the word none.
    [[nodiscard]] constexpr ::foundation::core::Option<SizeClass> size_class() const noexcept {
        return SizeClass::check(word_.template get<ReturnedClassField>());
    }

    [[nodiscard]] friend constexpr bool operator==(ReturnedBlock left, ReturnedBlock right) noexcept {
        return left.word_ == right.word_;
    }

private:
    ReturnedBlockWord word_{};
};

// The word in a freed block of the list (a link in a freed block).
class BlockLink final {
public:
    // The link to the block before, or to the end of the list for none.
    constexpr explicit BlockLink(ReturnedBlock before) noexcept
        : word_{before.is_none() ? kEnd : before.word().bits()} {}

    // The block that the link names, or none at the end of the list.  A word that
    // no push wrote names no class, or it is zero, and it ends the process.  A word
    // with a class can still name a wrong address, which the owner checks.
    // Complexity: O(1).
    [[nodiscard]] constexpr ReturnedBlock block_before() const noexcept {
        if (word_ == kEnd) return ReturnedBlock{};
        ReturnedBlock const named{
            ReturnedBlockWord::from_bits(word_).expect("the two fields use each bit of the word")};
        if (named.size_class().is_none()) [[unlikely]] {
            die_changed_();
        }
        return named;
    }

private:
    // The end of a list.  Its low byte 0xEE names no class.
    static constexpr std::uint64_t kEnd = 0x5AA55AA55AA55AEE;

    [[noreturn]] CRUCIBLE_COLD static void die_changed_() noexcept {
        ::foundation::core::fatal("foundation: a write after a release changed the link of a freed block, so the list "
                                  "of the blocks of its owner has no next block");
    }

    std::uint64_t word_;
};

// The list of the blocks that came home with no envelope (the push and the take).
class ReturnedBlocks final {
public:
    constexpr ReturnedBlocks() noexcept = default;
    ReturnedBlocks(ReturnedBlocks const&) =
        delete("a list lives in the inbox of its heap, where other threads reach it");
    ReturnedBlocks& operator=(ReturnedBlocks const&) = delete("a list lives in the inbox of its heap");

    // Puts the run with the newest block onto the list.  write_link writes the link
    // that it gets into the oldest block of the run, one time for each try.  A run of
    // one block has it as its newest and its oldest one.  Any thread can call it.
    // Complexity: one swap, and one more for each push of a different thread that
    // comes first.
    template <class WriteLink>
        requires ::foundation::linear::LentNothrowCall<WriteLink&, BlockLink>
    void push(ReturnedBlock newest, WriteLink&& write_link) noexcept {
        ReturnedBlock before = last_.load_acquire();
        for (;;) {
            ::foundation::linear::call_lent(write_link, BlockLink{before});
            bool const is_pushed =
                last_.cas_acq_rel(before, newest)
                    .match([](::foundation::core::Unit) noexcept { return true; },
                           [&before](::foundation::core::CasRefusal<ReturnedBlock> refusal) noexcept {
                               before = refusal.observed;
                               return false;
                           });
            if (is_pushed) return;
        }
    }

    // Takes the whole list and leaves it empty: the word of the block that came
    // last, or none.  Each block holds the link to the one before it.  Only the
    // owner of the heap calls it.  Complexity: one exchange.
    [[nodiscard]] ReturnedBlock take_all() noexcept { return last_.exchange_acq_rel(ReturnedBlock{}); }

    // True when the list holds a block.  Complexity: one load.
    [[nodiscard]] bool has_block() const noexcept { return !last_.load_acquire().is_none(); }

private:
    ::foundation::core::Atomic<ReturnedBlock> last_{ReturnedBlock{}};
};

}  // namespace foundation::alloc
