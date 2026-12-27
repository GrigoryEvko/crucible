// The compile-time checks of foundation/alloc/ChunkMap.h.

#include <foundation/alloc/ChunkMap.h>

#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Index.h>
#include <foundation/reflect/Annotation.h>

#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// The geometry: a chunk of 2 MiB is the chunk of a medium slab, a unit is the
// unit of a small slab, and an extent of 1 GiB holds 512 chunks.
static_assert(kChunkBytes == kSlabChunkBytes);
static_assert(kUnitsPerChunk == 32 && kSlabUnitBytes * kUnitsPerChunk == kChunkBytes);
static_assert(kChunksPerExtent == 512 && kExtentBytes == kChunkBytes * kChunksPerExtent);

// The ids of the heap table are 1 to 65,532, so no id is the entry of no
// owner, of a dirty chunk or of a span.
static_assert(heap_id_of(HeapSlot{::foundation::core::StaticIndex<0>{}}) == HeapId{1});
static_assert(heap_id_of(HeapSlot{::foundation::core::StaticIndex<kHeapCount - 1>{}}) == HeapId{kLastHeapId});
static_assert(owner_entry_of(HeapId{kFirstHeapId}) != ChunkOwner::none);
static_assert(static_cast<std::uint16_t>(owner_entry_of(HeapId{kLastHeapId})) + 1
              == static_cast<std::uint16_t>(ChunkOwner::dirty_even));
static_assert(heap_of(ChunkOwner::none).is_none());
static_assert(heap_of(ChunkOwner::dirty_even).is_none() && heap_of(ChunkOwner::dirty_odd).is_none());
static_assert(heap_of(ChunkOwner::span).is_none());
static_assert(heap_of(owner_entry_of(HeapId{kLastHeapId})).value_or(HeapId{1}) == HeapId{kLastHeapId});
static_assert(heap_of(owner_entry_of(HeapId{7})).value_or(HeapId{1}) == HeapId{7});

// An owned chunk is one word of 32 bits that no class makes from an index or
// from bytes: only the start of a chunk and the owner check give one.
static_assert(sizeof(OwnedChunk) == 4 && std::is_trivially_copy_constructible_v<OwnedChunk>);
static_assert(!std::is_constructible_v<OwnedChunk, ChunkIndex> && !std::is_default_constructible_v<OwnedChunk>);
static_assert(!std::is_trivially_copyable_v<OwnedChunk>);

// A claimed chunk is linear: it moves to its start and no copy, index or
// byte image makes one.  Neither token crosses to another thread.
static_assert(::foundation::linear::is_linear_type(^^ClaimedChunk));
static_assert(!std::is_copy_constructible_v<ClaimedChunk> && std::is_nothrow_move_constructible_v<ClaimedChunk>);
static_assert(!std::is_constructible_v<ClaimedChunk, ChunkIndex> && !std::is_default_constructible_v<ClaimedChunk>);
static_assert(!std::is_trivially_copyable_v<ClaimedChunk>);
static_assert(::foundation::reflect::carries_annotation(^^ClaimedChunk, ^^::foundation::transfer::not_sendable)
              && ::foundation::reflect::carries_annotation(^^OwnedChunk, ^^::foundation::transfer::not_sendable));

// The owner check takes a HeapId, which names no entry none and no span, so
// no chunk with no heap gives an OwnedChunk.
static_assert(std::is_invocable_v<decltype(&OwnedChunk::check), BiasedChunkMap, AddressWord, AddressWord, HeapId>);
static_assert(!std::is_invocable_v<decltype(&OwnedChunk::check), BiasedChunkMap, AddressWord, AddressWord, ChunkOwner>);

// The last chunk of each extent is its guard.
static_assert(!is_guard_chunk(ChunkIndex{0}));
static_assert(is_guard_chunk(ChunkIndex{511}));
static_assert(!is_guard_chunk(ChunkIndex{512}));
static_assert(is_guard_chunk(ChunkIndex{1023}));

// The two bases and the two lengths of a record are four types, so the door
// that builds a record cannot swap two of them.  Each has the size of its
// word.
static_assert(!std::is_same_v<WindowBase, RegionBase> && !std::is_same_v<WindowLength, RegionLength>);
static_assert(sizeof(WindowBase) == 8 && sizeof(RegionBase) == 8);
static_assert(sizeof(WindowLength) == 8 && sizeof(RegionLength) == 8);
static_assert(!std::is_convertible_v<AddressWord, WindowBase> && !std::is_convertible_v<WindowBase, RegionBase>);

// A record is five words.  It copies as words with a trivial copy constructor,
// and its seal keeps it from a byte image.
static_assert(sizeof(WindowRecord) == 40);
static_assert(std::is_trivially_copy_constructible_v<WindowRecord> && !std::is_trivially_copyable_v<WindowRecord>);

// The empty record holds no address, and a new table holds the empty record
// in each slot.
static_assert(WindowRecord{}.is_empty());
static_assert(!WindowRecord{}.is_in_window(AddressWord{0}));
static_assert(!WindowRecord{}.is_in_window(AddressWord{4096}));

namespace chunk_map_check {

[[nodiscard]] consteval bool is_new_table_empty() noexcept {
    WindowTable const table{};
    bool is_empty = table.host().is_empty();
    is_empty = is_empty && table.record(WindowSlot{::foundation::core::StaticIndex<kWindowSlots - 1>{}}).is_empty();
    return is_empty;
}

}  // namespace chunk_map_check

static_assert(chunk_map_check::is_new_table_empty());
static_assert(!std::is_copy_constructible_v<WindowTable>);

// The table holds one record for each slot and no other byte, and the host
// takes the first slot.
static_assert(sizeof(WindowTable) == kWindowSlots * sizeof(WindowRecord));
static_assert(kHostWindow.raw() == 0);

}  // namespace foundation::alloc
