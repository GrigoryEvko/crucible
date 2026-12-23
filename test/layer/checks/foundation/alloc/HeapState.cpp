// The compile-time checks of foundation/alloc/HeapState.h.

#include <foundation/alloc/HeapState.h>

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/reflect/NamedBytes.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// A heap state is 81 cache lines: the map word at offset 0 and the own entry
// at offset 8, the shape of the free test of the design probe, then the
// facts of the window, the bins with their erased marks in bit 0 of head,
// the partial slab heaps to the end of line 32, the outbox of 64 slots at
// offset 2048, the inbox with its stub envelope, the spare envelopes, the
// counts of the census and of the open envelopes, the fields of the life of
// a heap, the count of the ticks, the empty slab heaps, the slab heaps of the
// large runs, the lists of the waiting envelopes, and the spare bytes to the
// end of line 81.  NamedBytes names each byte from offset 0 to the end, and
// has_probe_shape gives the places of the design probe.
static_assert(sizeof(HeapState) == 5184 && alignof(HeapState) == 64);
static_assert(::foundation::reflect::NamedBytes<HeapState> && HeapState::has_probe_shape());

// The ids of the slab heaps of a heap differ: the row of the partial heaps,
// then the two empty heaps, then the row of the large runs, one after the
// other.  No id is none, and the last one fits the heap mark of a record.
static_assert(kFirstPartialHeap != SlabHeapId::none);
static_assert(static_cast<std::size_t>(kEmptySmallHeap)
              == static_cast<std::size_t>(kFirstPartialHeap) + kLastMediumClass + 1);
static_assert(static_cast<std::size_t>(kEmptyMediumHeap) == static_cast<std::size_t>(kEmptySmallHeap) + 1);
static_assert(static_cast<std::size_t>(kFirstLargeRunHeap) == static_cast<std::size_t>(kEmptyMediumHeap) + 1);
static_assert(static_cast<std::size_t>(kFirstLargeRunHeap) + kUnitsPerChunk - 1 <= 255);

// The count of the ticks is one word of 64 bits, which no process passes, and
// a new census reads the tick zero (the ticks).
static_assert(sizeof(HeapTick) == 8 && HeapCensus{}.ticks() == HeapTick{});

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

// A new state names no window and owns no chunk, so the sentinel starts with
// no map and the entry none (the sentinel).
static_assert(HeapState{}.chunk_map().is_empty());
static_assert(HeapState{}.self() == ChunkOwner::none);
static_assert(std::is_trivially_destructible_v<HeapState>);

// The cell of a thread is one word (the cell).
static_assert(sizeof(tls_heap_) == 8);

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

// A heap state and its bin stacks fit the slot of the heap table.
static_assert(sizeof(HeapState) + kBinStackBytes <= std::size_t{20} << 10);

}  // namespace foundation::alloc
