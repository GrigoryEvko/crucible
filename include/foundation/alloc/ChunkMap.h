#pragma once

// The window of the allocator of the base: its geometry, the id of a heap,
// the claims of chunks, and the record of a window (the window).  The owner
// entry of a chunk and the word that reads it are in
// foundation/alloc/OwnerMap.h, which this header includes.
//
//   kExtentShift, kExtentBytes     an extent: 1 GiB, 512 chunks
//   kChunksPerExtent               512.  The last chunk of an extent is its
//                                  guard (the extent)
//   HeapId                         the id of a heap, 1 to 65,532
//   UnitIndex                      a unit of a chunk
//   ClaimedChunk                   a chunk that one claim took, linear until
//                                  its start (the owned chunk)
//   OwnedChunk                     a chunk with built records whose entry
//                                  names a heap (the owned chunk)
//   OwnedChunk::check(map, a, base, self)
//                                  the OwnedChunk of the address a when its
//                                  entry is the heap self, or none
//   WindowBase, RegionBase         the first byte of a window and of its
//                                  metadata region, two roles of an
//                                  AddressWord
//   WindowLength, RegionLength     the bytes of a window and of its region,
//                                  two roles of a ByteCount
//   WindowRecord                   the base, the length, the biased map and
//                                  the metadata region of one window
//   WindowTable                    the record of each window: slot 0 is the
//                                  host, and slots 1 to 63 hold the windows
//                                  of the devices
//
// Window
//   One range of address space holds each small, medium and large block of
//   the host.  A window is a whole count of extents, and an extent is a whole
//   count of chunks.  So the chunk of a block is its address less the base of
//   the window, shifted right by kChunkShift.  A device gets a window of its
//   own, with a record of its own in the same table, so two devices never
//   share a chunk map.
//
// Extent
//   An extent of 1 GiB holds 512 chunks.  Its last chunk is never committed,
//   so a linear overflow out of the last block of one extent faults in the
//   guard before it reaches the next extent.  A window of N extents then
//   holds 511 * N chunks that a heap can own.
//
// Heap id
//   A HeapId names a heap, and a ChunkOwner is the entry of a chunk (the owner
//   entry of foundation/alloc/OwnerMap.h).  The two are two types: the niche of
//   an Option<HeapId> is 0xFFFF, the entry of a span.
//
// This header is in the layer F0_primitives of utils/rule-table.txt.  The
// window door foundation/alloc/Window.h builds each record.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Side.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

inline constexpr std::uint32_t kExtentShift = 30;
inline constexpr std::size_t kExtentBytes = std::size_t{1} << kExtentShift;
inline constexpr std::uint32_t kChunksPerExtent = std::uint32_t{1} << (kExtentShift - kChunkShift);

namespace side {

// The roles of the words of a window record: the first byte and the bytes of
// the window, and the first byte and the bytes of its metadata region.
struct WindowBase final {};
struct RegionBase final {};
struct WindowLength final {};
struct RegionLength final {};

}  // namespace side

// The first byte of a window and of its region, and the bytes of each.  Each
// role is its own type, so the door that builds a record cannot swap two of
// them.
using WindowBase = ::foundation::core::Side<side::WindowBase, AddressWord>;
using RegionBase = ::foundation::core::Side<side::RegionBase, AddressWord>;
using WindowLength = ::foundation::core::Side<side::WindowLength, ::foundation::core::ByteCount>;
using RegionLength = ::foundation::core::Side<side::RegionLength, ::foundation::core::ByteCount>;

// The id of a heap: 1 to kLastHeapId (the heap id).
struct HeapIdTag final {};
using HeapId = ::foundation::core::Id<HeapIdTag, std::uint16_t>;

// The count of the heaps of the heap table, host and device together.
inline constexpr std::uint32_t kHeapCount = 65532;
inline constexpr std::uint16_t kFirstHeapId = 1;
inline constexpr std::uint16_t kLastHeapId = 65532;

// The slot of a heap in the heap table.  Slot S holds the heap of the id
// S + 1.
using HeapSlot = ::foundation::core::Index<kHeapCount>;

[[nodiscard]] constexpr HeapId heap_id_of(HeapSlot slot) noexcept {
    return HeapId{static_cast<std::uint16_t>(slot.raw() + kFirstHeapId)};
}

// The entry of the chunks of a heap (the owner entry of
// foundation/alloc/OwnerMap.h).
[[nodiscard]] constexpr ChunkOwner owner_entry_of(HeapId heap) noexcept { return ChunkOwner{heap.raw()}; }

// The heap of an entry, or none for a chunk with no owner, for a dirty chunk and
// for a chunk of a span.
[[nodiscard]] constexpr ::foundation::core::Option<HeapId> heap_of(ChunkOwner owner) noexcept {
    if (owner == ChunkOwner::none || owner >= ChunkOwner::dirty_even) return ::foundation::core::none;
    return ::foundation::core::Option<HeapId>::some(HeapId{static_cast<std::uint16_t>(owner)});
}

// The index of a unit of 64 KiB in its chunk.
using UnitIndex = ::foundation::core::Index<kUnitsPerChunk>;

// True when the chunk is the guard of its extent (the extent).
[[nodiscard]] constexpr bool is_guard_chunk(ChunkIndex chunk) noexcept {
    return (chunk.raw() & (kChunksPerExtent - 1)) == kChunksPerExtent - 1;
}

class WindowRecord;
class OwnedChunk;
class ClaimedChunk;

namespace detail {

// The door of the chunk source to the private constructors of a ClaimedChunk
// and of an OwnedChunk (the owned chunk).  Its two doors are protected, and
// the chunk source of foundation/alloc/Window.h derives from it.  A class
// outside the base cannot name a class of detail, by the rule owners.
class OwnedChunkMint {
protected:
    [[nodiscard]] static constexpr ClaimedChunk mint_claimed_(ChunkIndex chunk) noexcept;
    [[nodiscard]] static constexpr OwnedChunk mint_owned_(ChunkIndex chunk) noexcept;
};

}  // namespace detail

// A chunk that one claim of the chunk source took and that no start built
// yet (the owned chunk).  The claim gives it, and the start of the chunk
// takes it by move, so each chunk has one claim and one start, and a start
// with no claim does not compile.  It is a linear value: each path gives it
// to a start.  A byte_seal keeps std::bit_cast from building one out of
// bytes.
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::transfer::not_sendable{}]] ClaimedChunk final {
public:
    ClaimedChunk(ClaimedChunk const&) = delete("a claim is for one start: a copy would start the chunk two times");
    ClaimedChunk& operator=(ClaimedChunk const&) = delete("a claim is for one start");
    constexpr ClaimedChunk(ClaimedChunk&&) noexcept = default;
    ClaimedChunk& operator=(ClaimedChunk&&) = delete("a claim names one chunk for its life");
    ~ClaimedChunk() = default;

    [[nodiscard]] constexpr ChunkIndex chunk() const noexcept { return ChunkIndex{chunk_}; }

private:
    friend class detail::OwnedChunkMint;

    constexpr explicit ClaimedChunk(ChunkIndex chunk) noexcept : chunk_{chunk.raw()} {}

    std::uint32_t chunk_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A chunk whose records are built and whose owner entry names a heap (the
// owned chunk).  Two doors make one.  The start of a chunk in the chunk
// source builds the records of the chunk, writes the entry, and gives the
// OwnedChunk.  The owner check gives one for a chunk whose entry in a
// BiasedChunkMap is the entry of the heap of the caller.  No other door writes
// the entry of a heap into the map of a source, so each OwnedChunk names
// built records.  The voucher of foundation/alloc/Metadata.h gives the Built
// of each record of the chunk from it.  A byte_seal keeps std::bit_cast from
// building one out of bytes.  A proof that one heap made on its thread does
// not cross to another thread.
class[[= ::foundation::transfer::not_sendable{}]] OwnedChunk final {
public:
    // The owner check: the chunk of an address of the window of the map, when
    // its entry is the entry of the heap self, or none (the owned chunk).  An
    // Option<OwnedChunk>, whose body comes after the class, because the Option
    // reads the complete class.  The caller proves that the address is inside
    // the window whose first byte is base, as for owner_of: a heap holds the map
    // and the base of one record.  A HeapId is never the entry none or the entry
    // of a span, so the door needs no test of self, and a caller reads the id of
    // its heap one time, out of its loop.  Each caller has these few instructions in
    // its own code, so a walk on cold caches reads no more line for them.
    // Complexity: O(1), the load of owner_of, one compare, one subtraction and one
    // shift.
    [[nodiscard, gnu::always_inline]] static auto check(BiasedChunkMap map, AddressWord address, AddressWord base,
                                                        HeapId self) noexcept;

    [[nodiscard]] constexpr ChunkIndex chunk() const noexcept { return ChunkIndex{chunk_}; }

private:
    friend class detail::OwnedChunkMint;

    constexpr explicit OwnedChunk(ChunkIndex chunk) noexcept : chunk_{chunk.raw()} {}

    std::uint32_t chunk_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

constexpr ClaimedChunk detail::OwnedChunkMint::mint_claimed_(ChunkIndex chunk) noexcept { return ClaimedChunk{chunk}; }
constexpr OwnedChunk detail::OwnedChunkMint::mint_owned_(ChunkIndex chunk) noexcept { return OwnedChunk{chunk}; }

inline auto OwnedChunk::check(BiasedChunkMap map, AddressWord address, AddressWord base, HeapId self) noexcept {
    using Checked = ::foundation::core::Option<OwnedChunk>;
    if (map.owner_of(address) != owner_entry_of(self)) return Checked{::foundation::core::none};
    std::uint64_t const offset = static_cast<std::uint64_t>(strip_tag(address)) - static_cast<std::uint64_t>(base);
    // The address lies in a window of at most 1 TiB, so the index of its chunk
    // keeps each bit in 32 bits.
    return Checked::some(
        OwnedChunk{ChunkIndex{::foundation::core::wrapping_narrow<std::uint32_t>(offset >> kChunkShift)}});
}

// The record of one window: its base, its length, its biased map and its
// metadata region (the window).  The empty record names no window and holds
// no byte.  Each field is a word of 8 bytes, so a copy of a record moves
// whole words.  A byte_seal of foundation/ByteSeal.h keeps std::bit_cast from
// building a record from bytes, as in a BiasedChunkMap.
class WindowRecord final {
public:
    constexpr WindowRecord() noexcept = default;
    constexpr WindowRecord(WindowRecord const&) noexcept = default;
    constexpr WindowRecord(WindowRecord&&) noexcept = default;
    constexpr WindowRecord& operator=(WindowRecord const&) noexcept = default;
    constexpr WindowRecord& operator=(WindowRecord&&) noexcept = default;
    ~WindowRecord() = default;

    [[nodiscard]] constexpr AddressWord base() const noexcept { return AddressWord{base_}; }
    [[nodiscard]] constexpr ::foundation::core::ByteCount length() const noexcept {
        return ::foundation::core::ByteCount{length_};
    }
    [[nodiscard]] constexpr BiasedChunkMap chunk_map() const noexcept { return chunk_map_; }
    [[nodiscard]] constexpr AddressWord region_base() const noexcept { return AddressWord{region_base_}; }
    [[nodiscard]] constexpr ::foundation::core::ByteCount region_length() const noexcept {
        return ::foundation::core::ByteCount{region_length_};
    }

    [[nodiscard]] constexpr bool is_empty() const noexcept { return length_ == 0; }

    // True when the address, with or without a tag byte, is inside the
    // window (the tag byte of foundation/alloc/OwnerMap.h).  One subtraction
    // and one compare, and the empty record holds no address.
    [[nodiscard]] constexpr bool is_in_window(AddressWord address) const noexcept {
        return static_cast<std::uint64_t>(strip_tag(address)) - base_ < length_;
    }

    // The count of the chunks of the window.
    [[nodiscard]] constexpr std::uint64_t chunk_count() const noexcept { return length_ >> kChunkShift; }

    // The chunk of an address of the window, with or without a tag byte.  The
    // chunk and the address guard memory, so each check of the two doors
    // below holds under each contract semantic.
    [[nodiscard]] constexpr ChunkIndex chunk_of(AddressWord address) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(is_in_window(address));
        std::uint64_t const offset = static_cast<std::uint64_t>(strip_tag(address)) - base_;
        return ChunkIndex{static_cast<std::uint32_t>(offset >> kChunkShift)};
    }

    // The address of the first byte of a chunk of the window.
    [[nodiscard]] constexpr AddressWord address_of(ChunkIndex chunk) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(chunk.raw() < chunk_count());
        return AddressWord{base_ + (std::uint64_t{chunk.raw()} << kChunkShift)};
    }

    // The entry of the chunk of a foreign address, or none for an address
    // outside the window.  Complexity: O(1).
    [[nodiscard]] ::foundation::core::Option<ChunkOwner> checked_owner_of(AddressWord address) const noexcept {
        if (!is_in_window(address)) return ::foundation::core::none;
        return ::foundation::core::Option<ChunkOwner>::some(chunk_map_.owner_of(address));
    }

private:
    friend struct detail::WindowRecordDoor;

    constexpr WindowRecord(WindowBase base, WindowLength length, BiasedChunkMap chunk_map, RegionBase region_base,
                           RegionLength region_length) noexcept
        : base_{static_cast<std::uint64_t>(base.value())},
          length_{length.value().raw()},
          chunk_map_{chunk_map},
          region_base_{static_cast<std::uint64_t>(region_base.value())},
          region_length_{region_length.value().raw()} {}

    std::uint64_t base_ = 0;
    std::uint64_t length_ = 0;
    BiasedChunkMap chunk_map_{};
    std::uint64_t region_base_ = 0;
    std::uint64_t region_length_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The count of the slots of the table of windows: the host and 63 devices.
// A process sees the accelerators of its own node, and a node of today holds
// at most 8, as the bench host does.  So 63 slots leave room for a node of
// many more devices.  The table is 64 records of 40 bytes, 2,560 bytes in the
// root.  A device past the table gets the error table_full from the window
// door, and the process does not end.
inline constexpr std::size_t kWindowSlots = 64;

// The slot of a window in the table.
using WindowSlot = ::foundation::core::Index<kWindowSlots>;

// The slot of the host window.
inline constexpr WindowSlot kHostWindow{::foundation::core::StaticIndex<0>{}};

// The refusal of the window door to put a record into the table.
enum class WindowTableError : std::uint8_t {
    // Each slot of a device holds the record of a window.
    table_full,
};

// The record of each window (the window).  A new table holds the empty record
// in each slot.  The window door writes the record of a slot one time, before
// it gives a block of the window: the record of the host at the init of the
// root, and the record of a device at the init of the window of the device.
// Each write takes the proof of the one writer of the table, which only the
// owner of the table makes (the writers of a table of
// foundation/alloc/Window.h), and each reader of a slot got a heap of its
// window after the write.  So each read is a plain load.
class WindowTable final {
public:
    constexpr WindowTable() noexcept = default;

    WindowTable(WindowTable const&) = delete("the table holds the one record of each window");
    WindowTable& operator=(WindowTable const&) = delete("the table holds the one record of each window");

    // A record is five words, so each read gives a copy.
    [[nodiscard]] constexpr WindowRecord record(WindowSlot slot) const noexcept { return records_[slot.raw()]; }

    [[nodiscard]] constexpr WindowRecord host() const noexcept { return records_[kHostWindow.raw()]; }

private:
    friend struct detail::WindowRecordDoor;

    // A plain array: core/Array.h includes core/Heap.h, and the allocation
    // door of core/Heap.h reads this header.  A WindowSlot is below the
    // count, so each subscript is inside the array.
    WindowRecord records_[kWindowSlots]{};
};

}  // namespace foundation::alloc
