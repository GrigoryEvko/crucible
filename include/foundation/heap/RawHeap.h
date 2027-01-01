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
//   RawHeap::take_of_address(test, bytes), RawHeap::release_address(test, first)
//                                          a block of the calling thread that goes
//                                          back by its address alone, and its
//                                          release on each thread
//   RawHeap::holds_address(test, first)    true for the address of a block of the
//                                          allocator of the base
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

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/RecallGateTesting.h>
#include <foundation/alloc/AmbientBlock.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/RunBox.h>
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

    [[nodiscard]] static HeapBoxes& run_boxes_(HeapState& heap) noexcept { return heap.run_boxes_(); }
    static void settle_boxes_(HeapState& heap, PageSpan const& span) noexcept {
        static_cast<void>(heap.settle_boxes_(span, span));
    }
    [[nodiscard]] static ::foundation::core::ElementCount
    count_boxed_units_with_no_mark_(HeapState const& heap) noexcept {
        return heap.count_boxed_units_with_no_mark_();
    }
    [[nodiscard]] static bool has_open_box_(HeapState const& heap) noexcept { return heap.has_open_box_(); }

    // Runs body while the gate of the heap is closed, as in the middle of a visit of the purger.
    template <class Body>
    static void with_closed_gate_(::foundation::effects::Test const& test, HeapState& heap, Body const& body) noexcept {
        // The thread of the heap calls it or waits for it, so no barrier is necessary.
        bool const has_run = heap.gate_.recall(::foundation::TestGateBarrier{test, []() noexcept {}}, body);
        CRUCIBLE_FATAL_INVARIANT(has_run);
    }
    [[nodiscard]] static bool has_filled_box_(HeapState const& heap) noexcept { return heap.has_filled_box_(); }
    [[nodiscard]] static BoxMarks box_marks_of_(HeapState const& heap, AddressWord block,
                                                SizeClass size_class) noexcept {
        std::uint64_t const offset =
            static_cast<std::uint64_t>(block) - static_cast<std::uint64_t>(heap.front_.window_base_);
        ChunkIndex const index{::foundation::core::wrapping_narrow<std::uint32_t>(offset >> kChunkShift)};
        ChunkBuilt const chunk = ChunkVoucher::chunk_of(heap.owned_chunk_(index));
        if (is_large_class(size_class)) return heap.chunk_records_.at(chunk)->box_marks();
        bool const is_small = slab_kind_of(size_class) == SlabKind::small;
        UnitIndex const unit = UnitIndex::mask(is_small ? offset >> kUnitShift : 0);
        return heap.slab_records_
            .at(ChunkVoucher::slab_of(heap.chunk_records_, chunk, unit).expect("a slab holds the block"))
            ->box_marks();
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

    // A block of the calling thread that goes back by its address alone, or the address 0 for a refusal, and its release
    // on each thread (the blocks of an address of foundation/alloc/AmbientBlock.h).  Complexity: O(1).
    [[nodiscard]] static ::foundation::alloc::AddressWord
    take_of_address(::foundation::effects::Test const& test, ::foundation::core::ByteCount bytes) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::AmbientBlockDoor::take_of_address(bytes);
    }
    static void release_address(::foundation::effects::Test const& test,
                                ::foundation::alloc::AddressWord first) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::AmbientBlockDoor::release_address(first);
    }
    // True for the address of a block of the allocator of the base.
    [[nodiscard]] static bool holds_address(::foundation::effects::Test const& test,
                                            ::foundation::alloc::AddressWord first) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::AmbientBlockDoor::holds_address(first);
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

    // Lends the boxes of the heap (foundation/alloc/RunBox.h) to visit, for a test that reads their runs or
    // plays the purger, and gives the value of visit.  Complexity: that of visit.
    template <class Visit>
    static auto with_run_boxes(::foundation::effects::Test const& test, ::foundation::alloc::HeapState& heap,
                               Visit const& visit) noexcept {
        static_cast<void>(test);
        return ::foundation::linear::call_lent(visit, ::foundation::alloc::detail::RawHeapDoor::run_boxes_(heap));
    }

    // Runs body while the gate of the heap is closed, as in the middle of a visit of the purger (the visits of
    // foundation/alloc/HeapState.h).  The purger flipped since the last slow path of the heap, because a slow
    // path reads the gate only then.  body makes no slow path of the heap in this process.  Complexity: that
    // of body.
    template <class Body>
    static void with_closed_gate(::foundation::effects::Test const& test, ::foundation::alloc::HeapState& heap,
                                 Body const& body) noexcept {
        ::foundation::alloc::detail::RawHeapDoor::with_closed_gate_(test, heap, body);
    }

    // Takes the pages of the span out of the boxes of the heap, as a take of a block on them does.  The heap
    // has a box with runs.  Complexity: the runs of the boxes, and the rest of a call that runs.
    static void settle_boxes(::foundation::effects::Test const& test, ::foundation::alloc::HeapState& heap,
                             ::foundation::alloc::PageSpan const& span) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::RawHeapDoor::settle_boxes_(heap, span);
    }

    // The two questions about the boxes of a heap: has_open_box is true while runs have no answer, and
    // has_filled_box also while an answer waits for its read (the late answer of foundation/alloc/RunBox.h).
    // Complexity: O(1).
    [[nodiscard]] static bool has_open_box(::foundation::effects::Test const& test,
                                           ::foundation::alloc::HeapState const& heap) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RawHeapDoor::has_open_box_(heap);
    }
    [[nodiscard]] static bool has_filled_box(::foundation::effects::Test const& test,
                                             ::foundation::alloc::HeapState const& heap) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RawHeapDoor::has_filled_box_(heap);
    }
    // The units with a page of an open box and no mark for it, which is none in a sound heap, and the marks of
    // the slab or of the chunk that a take of the block reads (the box marks of foundation/alloc/Metadata.h).
    // Complexity: the units of the runs of the boxes, and O(1).
    [[nodiscard]] static ::foundation::core::ElementCount
    count_boxed_units_with_no_mark(::foundation::effects::Test const& test,
                                   ::foundation::alloc::HeapState const& heap) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RawHeapDoor::count_boxed_units_with_no_mark_(heap);
    }
    [[nodiscard]] static ::foundation::alloc::BoxMarks box_marks_of(::foundation::effects::Test const& test,
                                                                    ::foundation::alloc::HeapState const& heap,
                                                                    ::foundation::alloc::SizeClass size_class,
                                                                    ::foundation::alloc::AddressWord block) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RawHeapDoor::box_marks_of_(heap, block, size_class);
    }

    // The address of a box of the heap.  A thread that plays the purger names the box with it in the three
    // functions behind it, because it has no other hold on the heap of a different thread.
    // Complexity of each: O(1).
    [[nodiscard]] static ::foundation::alloc::AddressWord address_of_box(::foundation::effects::Test const& test,
                                                                         ::foundation::alloc::HeapState& heap,
                                                                         ::foundation::alloc::BoxPlace place) noexcept {
        static_cast<void>(test);
        return __builtin_bit_cast(::foundation::alloc::AddressWord,
                                  &::foundation::alloc::detail::RawHeapDoor::run_boxes_(heap).at(place));
    }
    // Starts the call of a full box, as the purger does.
    static void start_box_call(::foundation::effects::Test const& test, ::foundation::alloc::AddressWord box) noexcept {
        ::foundation::alloc::BoxTurns& state = box_at_(test, box).state();
        CRUCIBLE_FATAL_INVARIANT(state.start_read() == ::foundation::alloc::BoxStart::started);
        state.start_call();
    }
    static void end_box_call(::foundation::effects::Test const& test, ::foundation::alloc::AddressWord box) noexcept {
        box_at_(test, box).state().end_call();
    }
    // True when the heap took the full box back.  A box that waits for the purger stays as it was.
    [[nodiscard]] static bool is_box_cancelled(::foundation::effects::Test const& test,
                                               ::foundation::alloc::AddressWord box) noexcept {
        ::foundation::alloc::BoxTurns& state = box_at_(test, box).state();
        if (state.start_read() == ::foundation::alloc::BoxStart::cancelled) return true;
        state.put_back();
        return false;
    }

private:
    [[nodiscard]] static ::foundation::alloc::RunBox& box_at_(::foundation::effects::Test const& test,
                                                              ::foundation::alloc::AddressWord box) noexcept {
        static_cast<void>(test);
        return *__builtin_bit_cast(::foundation::alloc::RunBox*, box);
    }
};

}  // namespace foundation::heap
