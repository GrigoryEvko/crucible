#pragma once

// The blocks of the owners that name no heap: the take of a block for the
// calling thread, and its release from each thread, by the bytes of the block
// alone (the ambient blocks).
//
//   detail::AmbientBlockDoor::take(bytes)
//                     the address of a block that holds the bytes, or the
//                     AllocError of a span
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
//     past it    a span of the source of the process, at 2 MiB
//                (foundation/alloc/Spans.h).  A larger alignment has no block,
//                and the caller refuses it before the take
//   A slot holds the bytes of its last owner.  A span reads zero.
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
//   process, because the ambient release sets the erased mark, and the flush
//   then compares each block with the record of its slab.  A count past 2 MiB
//   for a slot finds no span, and the count of a slot for a span names an
//   address outside the window.  Each of the two ends the process at the
//   release.
//
// Refusals
//   A window with no free chunk ends the process, as each take of a slot does
//   (the full window of foundation/alloc/Window.h).  A span that the kernel
//   refuses gives an AllocError.
//
// Threads
//   Each thread calls the two doors.  A thread with no heap claims one at its
//   first take or release.
//
// This header is in the layer F0_doors of utils/rule-table.txt, beside the
// span source.  src/foundation/alloc/Spans.cpp holds the bodies of the spans.

#include <foundation/NoObject.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>

namespace foundation::alloc::detail {

// The door of the ambient blocks to the raw doors of a HeapState and to the
// span source of the process.  It gives and takes raw words, so it is in
// namespace detail, and only the allocation door of foundation/core/Heap.h
// calls it.  A home owner row of utils/rule-table.txt keeps this definition in
// this header.
class AmbientBlockDoor final : ::foundation::NoObject<AmbientBlockDoor> {
public:
    // The address of a block that holds the bytes (the bytes).  The bytes are
    // above zero.  Complexity: O(1), the class of the bytes and one take from a
    // bin.  An empty bin takes the cold refill, and a span takes the cold take
    // of its source.
    [[nodiscard, gnu::always_inline]] static ::foundation::core::Result<AddressWord, AllocError>
    take(::foundation::core::ByteCount bytes) noexcept {
        ::foundation::core::Option<SizeClass> const size_class = class_of_rounded_bytes(bytes);
        if (size_class.is_none()) [[unlikely]] {
            return take_block_span_(bytes);
        }
        return current_heap().allocate(
            ::foundation::core::Option<SizeClass>{size_class}.expect("the test above found a class"));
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
        current_heap().release_any(
            ::foundation::core::Option<SizeClass>{size_class}.expect("the test above found a class"), first);
    }
};

}  // namespace foundation::alloc::detail
