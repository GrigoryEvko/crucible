#pragma once

// The testing door of the raw doors of a heap of the allocator of the base
// (the raw doors of foundation/alloc/HeapFront.h).
//
//   RawHeap::allocate(test, heap, c)       one block of the class c from the
//                                          bin of the class, as a raw word
//   RawHeap::release(test, heap, c, block) a raw word back into the bin of its
//                                          class
//   RawHeap::release_any(test, heap, c, block)
//                                          a raw word back to the heap of its
//                                          chunk (the ambient free)
//   RawHeap::write_first_word(test, block, word)
//                                          a write into the first 8 bytes of a
//                                          block, also of one that is free
//   RawHeap::read_first_word(test, block)  the first 8 bytes of a live block, or
//                                          of a part of it, also of one that no
//                                          owner wrote
//   RawHeap::step_pages(test, heap, cursor, bound)
//                                          one slice of a step over the pages of
//                                          the heap (foundation/alloc/FreePages.h)
//
// Raw doors
//   The tests of the engine drive the bins with raw words, also bad ones that
//   a flush must refuse.  Each door takes the Test context of
//   foundation/effects/Effect.h.  Only its testing door makes one, and the
//   rule owners refuses that door in a unit that ships.  So code that ships
//   reaches the raw doors only through a HeapScope of
//   foundation/heap/HeapScope.h (neg_raw_heap_with_a_background_context,
//   neg_heap_front_allocate_outside_its_doors).  No door that ships writes into a
//   freed block (neg_raw_heap_write_with_a_background_context).
//
// This header is in the layer F1_rest of utils/rule-table.txt, above
// foundation/effects.

#include <foundation/NoObject.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

namespace foundation::heap {

class RawHeap;

}  // namespace foundation::heap

namespace foundation::alloc::detail {

// The testing door of the raw doors of a HeapState.  Its members are private,
// and RawHeap is its one friend.  The invariant: each door of RawHeap takes
// the Test context, so no unit that ships reaches a raw door through it.  A
// home owner row of utils/rule-table.txt keeps this definition in this
// header.
class RawHeapDoor final : ::foundation::NoObject<RawHeapDoor> {
    friend class ::foundation::heap::RawHeap;

    [[nodiscard, gnu::always_inline]] static AddressWord allocate_(HeapState& heap, SizeClass size_class) noexcept {
        return heap.front_.allocate(size_class);
    }

    [[gnu::always_inline]] static void release_(HeapState& heap, SizeClass size_class, AddressWord block) noexcept {
        heap.front_.release(size_class, block);
    }

    [[gnu::always_inline]] static void release_any_(HeapState& heap, SizeClass size_class, AddressWord block) noexcept {
        HeapState::release_any(heap.front_, size_class, block);
    }

    [[nodiscard]] static PageCursor step_pages_(HeapState& heap, PageCursor from, PageSliceBound bound,
                                                HostPage host) noexcept {
        return heap.step_pages_(from, bound, host);
    }
};

}  // namespace foundation::alloc::detail

namespace foundation::heap {

// The raw doors of a heap for the tests of the engine (the raw doors).  The
// test context is the authority, and the doors read nothing of it.
class RawHeap final : ::foundation::NoObject<RawHeap> {
public:
    // One block of the class from the bin of the class (the fast paths of
    // foundation/alloc/HeapFront.h).  Complexity: O(1).
    [[nodiscard, gnu::always_inline]] static ::foundation::alloc::AddressWord
    allocate(::foundation::effects::Test const& test, ::foundation::alloc::HeapState& heap,
             ::foundation::alloc::SizeClass size_class) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RawHeapDoor::allocate_(heap, size_class);
    }

    // A raw word back into the bin of its class.  Complexity: O(1).
    [[gnu::always_inline]] static void release(::foundation::effects::Test const& test,
                                               ::foundation::alloc::HeapState& heap,
                                               ::foundation::alloc::SizeClass size_class,
                                               ::foundation::alloc::AddressWord block) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::RawHeapDoor::release_(heap, size_class, block);
    }

    // A raw word back to the heap of its chunk (the ambient free).
    // Complexity: O(1).
    [[gnu::always_inline]] static void release_any(::foundation::effects::Test const& test,
                                                   ::foundation::alloc::HeapState& heap,
                                                   ::foundation::alloc::SizeClass size_class,
                                                   ::foundation::alloc::AddressWord block) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::RawHeapDoor::release_any_(heap, size_class, block);
    }

    // Writes the word into the first 8 bytes of the block, as a write after its
    // release does (a link in a freed block of foundation/alloc/ReturnedBlocks.h).
    // The block is a slot of a window.  Complexity: O(1).
    static void write_first_word(::foundation::effects::Test const& test, ::foundation::alloc::AddressWord block,
                                 std::uint64_t word) noexcept {
        static_cast<void>(test);
        *__builtin_bit_cast(std::uint64_t*, block) = word;
    }

    // The first 8 bytes of the block, for a test of what a plain take leaves in them.
    // The block is live or a part of a live span.  Complexity: O(1).
    [[nodiscard]] static std::uint64_t read_first_word(::foundation::effects::Test const& test,
                                                       ::foundation::alloc::AddressWord block) noexcept {
        static_cast<void>(test);
        return *__builtin_bit_cast(std::uint64_t const*, block);
    }

    // One slice of a step over the pages of the heap, and the cursor of the next
    // one (the free pages of foundation/alloc/FreePages.h).  The heap belongs to
    // the calling thread and is not the sentinel.  A test can state a page of the host
    // that is a whole count of the real ones, so it runs the step of an aarch64 host.
    // Complexity: the bound.
    [[nodiscard]] static ::foundation::alloc::PageCursor
    step_pages(::foundation::effects::Test const& test, ::foundation::alloc::HeapState& heap,
               ::foundation::alloc::PageCursor from, ::foundation::alloc::PageSliceBound bound,
               ::foundation::alloc::HostPage host = ::foundation::alloc::HostPage{
                   ::foundation::os::host_page_bytes()}) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RawHeapDoor::step_pages_(heap, from, bound, host);
    }
};

}  // namespace foundation::heap
