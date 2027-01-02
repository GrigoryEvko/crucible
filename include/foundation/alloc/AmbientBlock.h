#pragma once

// The blocks of the owners that name no heap: the take of a block for the
// calling thread, and its release from each thread, by the bytes of the block
// alone (the ambient blocks).
//
//   detail::AmbientBlockDoor::take(bytes)
//                     the address of a block that holds the bytes, or the
//                     address 0 for a refusal
//   detail::AmbientBlockDoor::take_or_refusal(bytes)
//                     the address of a block that holds the bytes, or the
//                     TakeRefusal
//   detail::AmbientBlockDoor::take_huge(bytes, written_now, block)
//                     the block of take() with huge pages for its first
//                     written_now bytes, for a thread that writes them now and
//                     that can wait
//   detail::AmbientBlockDoor::take_zeroed_span(bytes),
//   detail::AmbientBlockDoor::take_zeroed_span_or_refusal(bytes)
//                     the same two takes for a block of more than 2 MiB, whose
//                     bytes read zero
//   detail::AmbientBlockDoor::take_large(bytes, alignment)
//                     the same take for more than 128 KiB, from the large blocks first
//   detail::AmbientBlockDoor::take_zeroed_large(bytes, alignment)
//                     a large block whose bytes read zero, or the address 0
//                     when the large blocks do not serve it
//   detail::AmbientBlockDoor::try_release(first, bytes)
//                     the release of a slot with no cold step, or the
//                     ReleaseNeed that names the release to call
//   detail::AmbientBlockDoor::release(first, bytes)
//                     the block back to its heap or to its span source
//   detail::AmbientBlockDoor::release_large(first, bytes)
//                     the same release for more than 128 KiB, also of a large block
//   detail::AmbientBlockDoor::take_of_address(bytes), release_address(first)
//                     the take and the release of a block that goes back by its
//                     address alone (the blocks of an address)
//   detail::AmbientBlockDoor::try_release_address(first)
//                     true when such a block went back with no cold step
//   detail::AmbientBlockDoor::holds_address(first)
//                     true for the address of a block of this allocator
//
// Bytes
//   The bytes of a take are the bytes of a layout, rounded up to a whole count
//   of its alignment (rounded_bytes_of of foundation/alloc/Layout.h).  The
//   release takes the same count.  So the two name one size class, and the
//   block holds the alignment of the layout with no word of it at the door.
//     to 128 KiB a slot of the class, from the bin of the heap of the calling
//                thread, at an alignment that divides the bytes
//     to 1 GiB   a large block of a space of the process, at 64 KiB
//                (foundation/alloc/LargeBlocks.h)
//     past it    a span of the source of the process, at 2 MiB, the largest
//                alignment of a layout (foundation/alloc/Spans.h)
//   A layout with an alignment of more than 64 KiB, and a block that no space serves,
//   take a slot of up to 2 MiB or a span.  The take of a large block thus needs the
//   alignment, and the release needs only the address.
//   A slot, a large block and a span each hold the bytes of their last owner, and
//   the plain takes write none of them.  For bytes that read zero, the caller
//   clears a slot.  A large block and a span know which of their bytes can be old, so
//   their zeroed takes clear those alone.
//
// Kept block
//   A thread keeps the large block that it gave last, when the block has at most 2 MiB.  Its next take of a block with
//   the same count of granules gets it, with no turn of a space.  The next block that it gives takes the place, and the
//   kept one then goes back to its space.  So a thread that gives a block and takes one of the same size, again and
//   again, needs no turn at all.
//   A kept block is no part of a hole, so no other take can use it.  A thread keeps one block, and it goes back at the
//   next turn of the idle bins, which each kIdleBinPeriod-th slow path of the heap runs, and at the end of the thread
//   (the idle bins of foundation/alloc/HeapState.h).  A thread that sleeps before that turn holds at most 2 MiB.
//   A thread with no heap keeps none.
//   The record of the block tells that it is kept, so a second release of it ends the process.  In a child of a fork, the
//   kept block of each other thread stays with its heap, as the blocks of its bins do.
//
// Release
//   A slot of the heap of the calling thread goes into the bin of its class,
//   and a slot of another heap goes into the outbox (release_any of
//   foundation/alloc/HeapState.h).  The release reads no record of the slab.
//   The class comes from the count of the owner, which is its own data.
//
//   A wrong count names another class or another kind of block.  A block in
//   the bin of a wrong class goes to a later owner of that class, which can
//   then write past its slot.  A flush of the bin before that ends the
//   process, because the flush compares each block with the record of its slab
//   (the checks of a release of foundation/alloc/HeapFront.h).  A count past 2 MiB
//   for a slot finds no large block and no span, and the count of a slot for one
//   of these names an address outside the window.  Each of the two ends the
//   process at the release.  So does a count with another number of granules of
//   64 KiB for a large block.
//
// Blocks of an address
//   Foreign code can hold a block and know only its address, such as the allocator hook of PyTorch.  The allocator then
//   finds the bytes itself:
//     a slot          the record of its slab has the class (the class of an address of foundation/alloc/Metadata.h)
//     a large block   the record of its first granule has the count of its granules (foundation/alloc/LargeSpace.h)
//     a span          no record has its bytes.  So the take asks for 64 bytes more, writes the bytes of the span and a
//                     mark there, and gives the address after them
//   A slot and a large block come from the plain take.  A span of a plain take ends the process at a release by its
//   address.
//   Foreign code has another allocator for a refusal, and the program itself has none.  So the last quarter of the window
//   stays for the program: when the claims of fresh chunks reach it, a take of an address that finds no block in its bin
//   gives the address 0.  With no such bound, the tensors of PyTorch fill the window of a process with a limited address
//   space, and the next small take of the program ends the process.  Threads that ask at the same time can each pass the
//   bound with one refill.
//   The release by the address asks no count of the owner, so no wrong count can reach it.  An address inside of a slot
//   reaches the bin of the class, and the flush of the bin ends the process.
//   Foreign code can mix the blocks of two allocators, and holds_address tells them apart.  No other allocator gets an
//   address of the window.  A span can lie where a map of the C library could lie, so the unit table of the spans decides
//   (foundation/alloc/Spans.h).  The mark tells a live block from one that went back, and it holds the address of the span.
//
// Refusals
//   No take ends the process at a refusal, whatever part of the allocator
//   refuses it (the refused takes of foundation/alloc/TakeRefusal.h).  The
//   take gives the address 0, which no block has, so its hot path builds no
//   result.  The caller then asks a second time with take_or_refusal, which
//   gives the reason, or the block when the host has it by then.  The two
//   takes ask for the same block.  A refused take of more than 2 MiB can have
//   unmapped free spans (the refusals of foundation/alloc/Spans.h), and each
//   other refused take leaves the allocator as it was.
//
// Threads
//   Each thread calls the doors.  A thread with no heap claims one at its
//   first take or release.  A release that gets no heap ends the process,
//   because a release gives no error.
//
//   A take that maps memory, or that takes purged memory, can start one thread
//   for the process: the memory helper, which gives free memory back.  The
//   types of a take do not show this.  A take that a bin or a stack serves
//   starts none, and a release starts none.
//
// This header is in the layer F0_doors of utils/rule-table.txt, beside the
// span source.  src/foundation/alloc/Spans.cpp holds the bodies of the spans.

#include <foundation/NoObject.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/alloc/Spans.h>
#include <foundation/alloc/TakeRefusal.h>
#include <foundation/core/Choice.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>

namespace foundation::alloc::detail {

// One block of the class from the heap of the calling thread, or the refusal
// of the take (the refusals).  src/foundation/alloc/Refill.cpp holds the body.
[[nodiscard, gnu::cold, gnu::noinline]] ::foundation::core::Result<AddressWord, TakeRefusal>
take_slot_(SizeClass size_class) noexcept;

// The bytes in front of a span that goes back by its address alone (the blocks of an address): the alignment of each such
// block.
inline constexpr std::size_t kSpanFrontBytes = 64;

// The cold steps of the blocks of an address.  The take gives a block that the bin of its class did not have, or the
// address 0 for a refusal.  The release takes each block that the hot release left: one of a thread with no heap, one
// whose bin or envelope is full, a large block and a span.  The third one answers for an address outside of the window
// of the calling thread.  src/foundation/alloc/AddressBlock.cpp holds the bodies.
[[nodiscard, gnu::cold, gnu::noinline]] AddressWord take_of_address_cold_(::foundation::core::ByteCount bytes) noexcept;
// The same take for bytes past kLargestDoorSlotBytes, which asks the large blocks first.  A program calls it for each
// large block, so it has no mark for cold code.
[[nodiscard, gnu::noinline]] AddressWord take_large_of_address_(::foundation::core::ByteCount bytes) noexcept;
[[gnu::cold, gnu::noinline]] void release_address_cold_(AddressWord first) noexcept;
[[nodiscard, gnu::cold, gnu::noinline]] bool holds_address_(AddressWord first) noexcept;

// The granules of the largest block that a thread keeps: 2 MiB (the kept block).
inline constexpr std::uint32_t kMostKeptGranules = 32;

// The release that a block still needs after AmbientBlockDoor::try_release.
enum class ReleaseNeed : std::uint8_t {
    // The slot went back.
    none,
    release_slot,
    release_large,
};

// The door of the ambient blocks to the raw doors of a HeapState and to the
// span source of the process.  It gives and takes raw words, so it is in
// namespace detail, and only the allocation door of foundation/core/Heap.h
// calls it.  A home owner row of utils/rule-table.txt keeps this definition in
// this header.
class AmbientBlockDoor final : ::foundation::NoObject<AmbientBlockDoor> {
public:
    // The address of a block that holds the bytes (the bytes), or the address
    // 0 for a refusal (the refusals).  The bytes are above zero.  Complexity:
    // O(1), the class of the bytes and one take from a bin.  An empty bin
    // takes the cold refill, and a span takes the cold take of its source.
    [[nodiscard, gnu::always_inline]] static AddressWord take(::foundation::core::ByteCount bytes) noexcept {
        ::foundation::core::Option<SizeClass> const size_class = class_of_rounded_bytes(bytes);
        if (size_class.is_none()) [[unlikely]] {
            return try_take_block_span_(bytes);
        }
        return current_front().allocate<RefusedBlock::gives_null>(
            ::foundation::core::Option<SizeClass>{size_class}.expect("the test above found a class"));
    }
    // The same for bytes past kLargestDoorSlotBytes at the alignment of their layout: a large block, or the block of
    // take when no space serves the bytes.  Complexity: the take of a space (foundation/alloc/LargeBlocks.h).
    [[nodiscard, gnu::always_inline]] static AddressWord take_large(::foundation::core::ByteCount bytes,
                                                                    std::size_t alignment) noexcept {
        if (alignment <= kGranuleBytes) [[likely]] {
            AddressWord const block = try_take_large(bytes);
            if (block != AddressWord{0}) [[likely]]
                return block;
        }
        return take(bytes);
    }
    // The large block of the bytes alone, or the address 0 when no space serves them: the kept block of the thread, or a
    // block of a space.  Complexity: O(1) for the kept block, and else the take of a space.
    [[nodiscard, gnu::always_inline]] static AddressWord try_take_large(::foundation::core::ByteCount bytes) noexcept {
        GranuleRun const kept = take_out_kept_(bytes);
        return kept.is_empty() ? process_large_blocks.take(bytes) : process_large_blocks.take_kept(kept);
    }
    // A large block whose bytes read zero, or the address 0 when no space serves the bytes.  The caller then asks for a
    // slot or for a zeroed span.  Complexity: the same take, and one write over the old bytes.
    [[nodiscard]] static AddressWord take_zeroed_large(::foundation::core::ByteCount bytes,
                                                       std::size_t alignment) noexcept {
        if (alignment > kGranuleBytes) return AddressWord{0};
        GranuleRun const kept = take_out_kept_(bytes);
        return kept.is_empty() ? process_large_blocks.take_zeroed(bytes)
                               : process_large_blocks.take_kept_zeroed(kept, bytes);
    }

    // The same block as from take, or the refusal of the take, for the cold path of a
    // caller that got the address 0 (the refusals).  It is the second request
    // of that caller, so a span waits for no other refused take.
    [[nodiscard]] static ::foundation::core::Result<AddressWord, TakeRefusal>
    take_or_refusal(::foundation::core::ByteCount bytes) noexcept {
        ::foundation::core::Option<SizeClass> const size_class = class_of_rounded_bytes(bytes);
        if (size_class.is_none()) return take_block_span_(bytes);
        return take_slot_(::foundation::core::Option<SizeClass>{size_class}.expect("the test above found a class"));
    }

    // The same block for a thread that writes its first written_now bytes right after the take and that can wait (the
    // huge pages of a take of foundation/alloc/Spans.h), or the address 0 for a refusal.  A block of at most 2 MiB is
    // the slot of take().  The caller asks again with take_or_refusal, as after take().  Complexity: the take, and one
    // page fault for each unit of 2 MiB of these bytes with no page.
    [[nodiscard]] static AddressWord take_huge(::foundation::core::ByteCount bytes,
                                               ::foundation::core::ByteCount written_now,
                                               ::foundation::core::Block block) noexcept {
        if (class_of_rounded_bytes(bytes).is_some()) return take(bytes);
        return try_take_huge_block_span_(bytes, written_now, block);
    }

    // The two takes for a block of more than 2 MiB whose bytes read zero: the address,
    // or the address 0, and the address, or the refusal (the bytes).  Complexity: the
    // take of a span, and one write over its old bytes.
    [[nodiscard]] static AddressWord take_zeroed_span(::foundation::core::ByteCount bytes) noexcept {
        return try_take_zeroed_block_span_(bytes);
    }
    [[nodiscard]] static ::foundation::core::Result<AddressWord, TakeRefusal>
    take_zeroed_span_or_refusal(::foundation::core::ByteCount bytes) noexcept {
        return take_zeroed_block_span_(bytes);
    }

    // The release of a slot that needs no cold step (try_release_any of
    // foundation/alloc/HeapState.h).  For each other block it changes nothing, and
    // it names the release that the caller must call.  Complexity: O(1).
    [[nodiscard, gnu::always_inline]] static ReleaseNeed try_release(AddressWord first,
                                                                     ::foundation::core::ByteCount bytes) noexcept {
        ::foundation::core::Option<SizeClass> const size_class = door_class_of_rounded_bytes(bytes);
        if (size_class.is_none()) [[unlikely]] {
            return ReleaseNeed::release_large;
        }
        bool const is_released = HeapState::try_release_any(
            current_front(), ::foundation::core::Option<SizeClass>{size_class}.expect("the test above found a class"),
            first);
        return is_released ? ReleaseNeed::none : ReleaseNeed::release_slot;
    }

    // The block at first back to its heap or to its span source (the release).
    // The bytes are the bytes of the take.  Complexity: O(1), the class of the
    // bytes and one ambient free.  A span takes the cold give of its source.
    [[gnu::always_inline]] static void release(AddressWord first, ::foundation::core::ByteCount bytes) noexcept {
        ::foundation::core::Option<SizeClass> const size_class = class_of_rounded_bytes(bytes);
        if (size_class.is_none()) [[unlikely]] {
            give_block_span_(first, bytes);
            return;
        }
        HeapState::release_any(current_front(),
                               ::foundation::core::Option<SizeClass>{size_class}.expect("the test above found a class"),
                               first);
    }
    // The same for bytes past kLargestDoorSlotBytes: the address tells if the block is a large one.  Complexity: the give
    // of a space.
    [[gnu::always_inline]] static void release_large(AddressWord first, ::foundation::core::ByteCount bytes) noexcept {
        // The writes of a large block push the heap of the thread out of the caches, with the tables of its address.
        // The heap is the next thing that the thread asks for, so its page comes beside this give.
        HeapFront& front = current_front();
        ::foundation::core::prefetch<::foundation::core::PrefetchAccess::read, 3>(front);
        GranuleRun const run = process_large_blocks.run_to_give(first, bytes);
        if (run.is_empty()) [[unlikely]] {
            release(first, bytes);
            return;
        }
        give_large(front, run);
    }
    // A large block of the calling thread, whose front the caller has: the thread keeps it, and the block that it kept
    // before goes back to its space (the kept block).  Complexity: O(1) with none kept before, and else the give of a
    // space.
    [[gnu::always_inline]] static void give_large(HeapFront& front, GranuleRun run) noexcept {
        if (run.count > kMostKeptGranules || is_sentinel(front)) {
            process_large_blocks.give(run);
            return;
        }
        GranuleRun const before = run_of_kept_(front.kept_large_());
        process_large_blocks.keep(run);
        front.set_kept_large_(__builtin_bit_cast(KeptLarge, run));
        if (!before.is_empty()) process_large_blocks.give(before);
    }

    // The take of a block that goes back by its address alone, or the address 0 for a refusal, and the release of such a
    // block (the blocks of an address).
    [[nodiscard, gnu::always_inline]] static AddressWord take_of_address(::foundation::core::ByteCount bytes) noexcept {
        ::foundation::core::Option<SizeClass> const size_class = door_class_of_rounded_bytes(bytes);
        if (size_class.is_none()) [[unlikely]] {
            return take_large_of_address_(bytes);
        }
        SizeClass const found =
            ::foundation::core::Option<SizeClass>{size_class}.expect("the test above found a class");
        HeapFront& front = current_front();
        if (!ConstantBlockDoor::holds_block(front, found)) [[unlikely]] {
            return take_of_address_cold_(bytes);
        }
        return ConstantBlockDoor::pop(front, found);
    }
    [[gnu::always_inline]] static void release_address(AddressWord first) noexcept {
        if (!try_release_address(first)) [[unlikely]] {
            release_address_cold_(first);
        }
    }

    // The release of a slot by its address alone, which needs no cold step.  It gives false for each other block and
    // changes nothing then, and the caller calls release_address_cold_ for the same block.  Complexity: O(1), the release
    // of a slot and two loads of the records of its chunk.
    [[nodiscard, gnu::always_inline]] static bool try_release_address(AddressWord first) noexcept {
        HeapFront& front = current_front();
        AddressWord const word = strip_tag(first);
        std::uint64_t const offset = static_cast<std::uint64_t>(word) - static_cast<std::uint64_t>(front.window_base_);
        if (offset >= front.window_bytes_) [[unlikely]] {
            return false;
        }
        ::foundation::core::Option<SizeClass> const size_class = ChunkVoucher::class_of_live_block(
            HeapState::behind(front).slab_records_, ::foundation::core::ByteCount{offset});
        if (size_class.is_none()) [[unlikely]] {
            return false;
        }
        return HeapState::try_release_inside_(
            front, ::foundation::core::Option<SizeClass>{size_class}.expect("the test above found a class"), word);
    }

    // True for the address of a block of this allocator (the blocks of an address).  Complexity: O(1), two compares for a
    // slot.
    [[nodiscard, gnu::always_inline]] static bool holds_address(AddressWord first) noexcept {
        HeapFront const& front = current_front();
        std::uint64_t const offset =
            static_cast<std::uint64_t>(strip_tag(first)) - static_cast<std::uint64_t>(front.window_base_);
        if (offset >= front.window_bytes_) [[unlikely]] {
            return holds_address_(first);
        }
        return true;
    }

private:
    // The kept block of the thread when it has the count of granules for the bytes, or the empty run.  The thread keeps
    // it no more then.
    [[nodiscard, gnu::always_inline]] static GranuleRun take_out_kept_(::foundation::core::ByteCount bytes) noexcept {
        HeapFront& front = current_front();
        GranuleRun const kept = run_of_kept_(front.kept_large_());
        if (kept.count != LargeBlocks::granules_of(bytes)) return GranuleRun{};
        front.set_kept_large_(KeptLarge::none);
        return kept;
    }
    [[nodiscard, gnu::always_inline]] static GranuleRun run_of_kept_(KeptLarge kept) noexcept {
        return __builtin_bit_cast(GranuleRun, kept);
    }
};

}  // namespace foundation::alloc::detail
