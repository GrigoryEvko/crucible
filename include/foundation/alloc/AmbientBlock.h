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
//   detail::AmbientBlockDoor::take_zeroed_span(bytes),
//   detail::AmbientBlockDoor::take_zeroed_span_or_refusal(bytes)
//                     the same two takes for a block of more than 2 MiB, whose
//                     bytes read zero
//   detail::AmbientBlockDoor::try_release(first, bytes)
//                     true when the block went back with no cold step
//   detail::AmbientBlockDoor::release(first, bytes)
//                     the block back to its heap or to its span source
//
// Bytes
//   The bytes of a take are the bytes of a layout, rounded up to a whole count
//   of its alignment (rounded_bytes_of of foundation/alloc/Layout.h).  The
//   release takes the same count.  So the two name one size class, and the
//   block holds the alignment of the layout with no word of it at the door.
//     to 2 MiB   a slot of the class, from the bin of the heap of the calling
//                thread, at an alignment that divides the bytes
//     past it    a span of the source of the process, at 2 MiB, the largest
//                alignment of a layout (foundation/alloc/Spans.h)
//   A slot and a span each hold the bytes of their last owner, and the two plain
//   takes write none of them.  For bytes that read zero, the caller clears a slot.
//   A span knows which of its bytes can be old, so its zeroed takes clear those
//   alone (zero and poison of foundation/alloc/Spans.h).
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
//   for a slot finds no span, and the count of a slot for a span names an
//   address outside the window.  Each of the two ends the process at the
//   release.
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
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Spans.h>
#include <foundation/alloc/TakeRefusal.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>

namespace foundation::alloc::detail {

// One block of the class from the heap of the calling thread, or the refusal
// of the take (the refusals).  src/foundation/alloc/Refill.cpp holds the body.
[[nodiscard, gnu::cold, gnu::noinline]] ::foundation::core::Result<AddressWord, TakeRefusal>
take_slot_(SizeClass size_class) noexcept;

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

    // The same block, or the refusal of the take, for the cold path of a
    // caller that got the address 0 (the refusals).  It is the second request
    // of that caller, so a span waits for no other refused take.
    [[nodiscard]] static ::foundation::core::Result<AddressWord, TakeRefusal>
    take_or_refusal(::foundation::core::ByteCount bytes) noexcept {
        ::foundation::core::Option<SizeClass> const size_class = class_of_rounded_bytes(bytes);
        if (size_class.is_none()) return take_block_span_(bytes);
        return take_slot_(::foundation::core::Option<SizeClass>{size_class}.expect("the test above found a class"));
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
    // foundation/alloc/HeapState.h).  It gives false for each other block and
    // changes nothing then, and the caller calls release for the same block.
    // Complexity: O(1).
    [[nodiscard, gnu::always_inline]] static bool try_release(AddressWord first,
                                                              ::foundation::core::ByteCount bytes) noexcept {
        ::foundation::core::Option<SizeClass> const size_class = class_of_rounded_bytes(bytes);
        if (size_class.is_none()) [[unlikely]] {
            return false;
        }
        return HeapState::try_release_any(
            current_front(), ::foundation::core::Option<SizeClass>{size_class}.expect("the test above found a class"),
            first);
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
};

}  // namespace foundation::alloc::detail
