// The compile-time checks of foundation/alloc/HeapState.h.

#include <foundation/alloc/HeapState.h>

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/reflect/NamedBytes.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// A heap state is 92 cache lines: the front, the partial slab heaps and their
// padding to the end of line 41, the outbox of 64 slots at offset 2624, the inbox
// with its stub envelope and the line of the returned blocks, one line with the
// views of the records, the active classes, the envelopes of the heap, the gate and the
// word of the look, the empty slab heaps, the slab heaps of the large runs, the lists of the
// waiting envelopes, the epoch and the rest of the page step, the lengths of the free
// runs, and in line 92 the fields of the life of a heap and the words of the visits.
// NamedBytes names each byte from offset 0 to the end, and has_probe_shape gives the
// places of the design probe.
static_assert(sizeof(HeapState) == 5888 && alignof(HeapState) == 64);
static_assert(::foundation::reflect::NamedBytes<HeapState> && HeapState::has_probe_shape());
static_assert(HeapState::keeps_slow_path_line());
// The slices of a page step come between two ticks.  Each slice looks at one chunk
// or more, and it has room for a run of a whole chunk, so a step ends (the page steps).
// One call of the page source takes the runs of a slice.  Each
// gap divides the next larger one, so an event of a page slice passes no turn of a
// drain, an event of a drain passes no turn of the idle bins, and such a turn passes no tick.
static_assert(kDrainSliceGap % kPageSliceGap == 0 && kIdleBinPeriod % kDrainSliceGap == 0);
static_assert(kHeapTickPeriod % kIdleBinPeriod == 0 && kIdleBinPeriod < kHeapTickPeriod);
static_assert(kDrainSliceGap < kHeapTickPeriod && kPageSlice.runs != 0 && kPageSlice.runs <= kMaxFreeRuns);
static_assert(kPageSlice.chunks != 0 && kPageSlice.map_entries != 0 && kPageSlice.pages >= kPagesPerChunk);
// The slice of a busy heap and the one with no call for many ranges walk one chunk each.
static_assert(kBusyPageSlice.chunks == 1 && kBusyPageSlice.map_entries != 0);
static_assert(kBusyPageSlice.runs > 1 && kBusyPageSlice.runs < kPageSlice.runs);
static_assert(kBusyPageSlice.pages == kPagesPerChunk && kSingleRunSlice.pages == kPagesPerChunk);
static_assert(kSingleRunSlice.chunks == 1 && kSingleRunSlice.map_entries != 0 && kSingleRunSlice.runs == 1);
// Where each run costs a call, a slow heap has fewer runs in a slice, and it walks as far.
static_assert(kSplitPageSlice.runs > 1 && kSplitPageSlice.runs < kPageSlice.runs);
static_assert(kSplitPageSlice.chunks == kPageSlice.chunks && kSplitPageSlice.pages == kPageSlice.pages);
// A heap keeps two empty chunks, and one for each eight chunks from 24 on (the
// empty chunks).
static_assert(kept_empty_chunks(0) == 2 && kept_empty_chunks(23) == 2);
static_assert(kept_empty_chunks(24) == 3 && kept_empty_chunks(800) == 100);
// A pointer to the front of a claimed heap casts to a pointer to its state
// (HeapState::behind), because the front is the first member of a class with a
// standard layout.
static_assert(std::is_standard_layout_v<HeapState> && HeapState::front_names_its_state());

// The ids of the slab heaps of a heap differ: the row of the partial heaps,
// then the two empty heaps, then the row of the large runs, one after the
// other.  No id is none, and the last one fits the heap mark of a record.
static_assert(kFirstPartialHeap != SlabHeapId::none);
static_assert(static_cast<std::size_t>(kEmptySmallHeap)
              == static_cast<std::size_t>(kFirstPartialHeap) + kLastMediumClass + 1);
static_assert(static_cast<std::size_t>(kEmptyMediumHeap) == static_cast<std::size_t>(kEmptySmallHeap) + 1);
static_assert(static_cast<std::size_t>(kFirstLargeRunHeap) == static_cast<std::size_t>(kEmptyMediumHeap) + 1);
static_assert(static_cast<std::size_t>(kFirstLargeRunHeap) + kUnitsPerChunk - 1 <= 255);

// A new census reads the tick zero (the ticks).
static_assert(HeapCensus{}.ticks() == HeapTick{});

// A heap of the life of a heap: the node is the slot of a node of a node
// set, and a new state has no holder and no open scope.
static_assert(sizeof(HeapNode) == 4);
static_assert(!HeapState{}.has_open_scope());

// A heap state lives at its place.
static_assert(!std::is_copy_constructible_v<HeapState> && !std::is_copy_assignable_v<HeapState>);

// The inbox is the one part of a heap that other threads reach, and it lives
// in its heap (the remote free).  Its queue names each of its bytes.  The
// token of its consumer does not copy, and no public constructor builds one.
static_assert(!std::is_copy_constructible_v<HeapInbox> && !std::is_move_constructible_v<HeapInbox>);
static_assert(::foundation::reflect::NamedBytes<HeapInbox>);
static_assert(!std::is_copy_constructible_v<HeapInboxConsumer> && !std::is_default_constructible_v<HeapInboxConsumer>);
static_assert(!std::is_trivially_copyable_v<HeapInboxConsumer> && !std::is_implicit_lifetime_v<HeapInboxConsumer>);

// The proof of a claim stays in the frame of its test (the claimed heap).
// Its owner entry names each of its bytes.
static_assert(!std::is_copy_constructible_v<ClaimedHeap> && !std::is_move_constructible_v<ClaimedHeap>);
static_assert(::foundation::reflect::NamedBytes<ClaimedHeap>);

// A new state names no window and owns no chunk, so the sentinel heap starts
// with no map and the entry none (the sentinel heap).
static_assert(HeapState{}.chunk_map().is_empty());
static_assert(HeapState{}.self() == ChunkOwner::none);
static_assert(std::is_trivially_destructible_v<HeapState>);

// The bins: 128 addresses for each class to 128 bytes, 632 for the classes 9
// to 32, and 2 for each class of 10 KiB and more: 1,720 addresses.
static_assert(detail::kBinStacks.first[1] == 0 && detail::kBinStacks.first[9] == 8 * 128);
static_assert(detail::kBinStacks.first[33] - detail::kBinStacks.first[9] == 632);
static_assert(detail::kBinStacks.first[kSizeClassCount + 1] == 1720 && kBinStackBytes == 13760);

// The classes with a slab are 1 to 52.
static_assert(is_slab_class(SizeClass::constant<1>()) && is_slab_class(SizeClass::constant<52>()));
static_assert(!is_slab_class(SizeClass::constant<53>()));

// The classes of the large runs are 53 to 64.
static_assert(is_large_class(SizeClass::constant<53>()) && is_large_class(SizeClass::constant<64>()));
static_assert(!is_large_class(SizeClass::constant<52>()));

// A heap state, its bin stacks and its boxes fit the slot of the heap table.  The boxes start a cache line of
// their own, because the purger reaches them, and no other part of the slot lies behind them.  The page of
// the boxes also holds the last bin stacks, so the boxes use no page more (the boxes of a heap).
static_assert(kHeapBoxesPlace % 64 == 0 && kHeapBoxesPlace == sizeof(HeapState) + kBinStackBytes);
static_assert(kHeapBoxesPlace + sizeof(HeapBoxes) <= kHeapSlotBytes);
static_assert(kHeapBoxesPlace % 4096 != 0 && kHeapBoxesPlace / 4096 == (kHeapSlotBytes - 1) / 4096);
// The records of the slabs and of the chunks have one bit for each box (the box marks of
// foundation/alloc/Metadata.h).
static_assert(kBoxesOfHeap <= 8 && mark_of(BoxPlace::mask(0)) == BoxMarks{1}
              && mark_of(BoxPlace::mask(1)) == BoxMarks{2});
static_assert(with_marks(BoxMarks{1}, BoxMarks{2}) == BoxMarks{3}
              && without_marks(BoxMarks{3}, BoxMarks{1}) == BoxMarks{2});

}  // namespace foundation::alloc
