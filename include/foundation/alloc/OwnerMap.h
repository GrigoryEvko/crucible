#pragma once

// The owner of the chunk of an address: the words that a take and a release of
// the allocator of the base read outside their bins.
//
//   kChunkShift, kChunkBytes       a chunk: 2 MiB at an address that is a
//                                  whole count of 2 MiB
//   kUnitsPerChunk                 the units of 64 KiB of one chunk: 32
//   AddressWord                    the address of a byte of a window, as a
//                                  64-bit word that no path reads through
//   strip_tag(address)             the address with no tag byte (the tag
//                                  byte)
//   ChunkIndex                     a chunk of a window, from zero at its base
//   ChunkOwner                     the entry of a chunk in the chunk map: no
//                                  owner, a heap, or a chunk of a span
//   BiasedChunkMap                 the word that reads the owner of the
//                                  chunk of an address with a shift and a
//                                  load (the map read)
//
// Light header
//   Each unit that holds an owner of the base reads this header, through
//   foundation/alloc/HeapFront.h.  So it holds only what a take and a release
//   read.  foundation/alloc/ChunkMap.h holds the id of a heap, the claims of
//   chunks and the records of the windows.
//
// Owner entry
//   The chunk map holds one ChunkOwner of 16 bits for each chunk of a window.
//   Zero means no owner, so a map that the kernel gives as zero pages is a
//   map of free chunks.  The value 0xFFFF means a chunk of a span.  The two
//   values before it mean a dirty chunk (the chunks at rest of
//   foundation/alloc/Window.h).  Each other value is the id of the heap that
//   owns the chunk.  One heap table gives the ids of the host heaps and of the
//   device heaps, so an envelope of a host thread can name a heap of a device.
//
// Map read
//   A BiasedChunkMap holds the address of the map less two bytes for each
//   chunk below the base of the window.  The entry of an address is then at
//   the word plus (address >> kChunkShift) * 2: one shift and one load with
//   an index, and the word is a copy in the heap state of the reader (shrq,
//   movq, movzwl on x86-64).  The word is a number, so the sum wraps with no
//   undefined behavior, and the read turns the sum into a pointer only at the
//   load.  owner_of reads only the entry of an address of its window, and
//   the caller proves that fact: a block that the allocator gave is inside
//   its window.  WindowRecord::checked_owner_of of foundation/alloc/ChunkMap.h
//   compares a foreign address with the window first.
//
//   One thread writes the entry of a chunk: the thread that takes or gives
//   back the chunk, before it gives out a block of it, or after the last
//   block of it ended.  Only a dirty entry has two writers, a take and the
//   purge, and each of them swaps it.  The entry is an Atomic<ChunkOwner> cell of
//   foundation/core/Atomic.h: the write is a release store, and owner_of is
//   an acquire load.  A thread that frees a block got the block through a
//   publish that happens after the write.  But the census of a heap reads
//   the entry of each claimed chunk of the window, also a chunk that another
//   thread claims at the same time, so each read is atomic.  On x86-64 the
//   acquire load is the same movzwl, and on aarch64 it is one ldarh.
//
// Tag byte
//   On aarch64 a load or a store ignores the top byte of its address (top
//   byte ignore), so a pointer can hold a tag in its bits 56 to 63, as the
//   memory tags of MTE and of HWASan do.  The chunk of a tagged address is
//   the chunk of the same address with no tag.  So owner_of and the window
//   tests of foundation/alloc/ChunkMap.h read each address through strip_tag,
//   and on aarch64 the owner read is one bit-field extract and one load.  A
//   process of the base on x86-64 has no tagged address: with no linear address
//   masking, a tagged address faults at its first use.  So strip_tag keeps each
//   bit there, and the owner read stays a shift and a load.  The user range of
//   Linux is 48 bits, or 52 bits with the large virtual addresses of
//   aarch64, so each window lies below 2^56.
//
// This header is in the layer F0_primitives of utils/rule-table.txt.  The
// window door foundation/alloc/Window.h builds each map.

#include <foundation/ByteSeal.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Id.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

inline constexpr std::uint32_t kChunkShift = 21;
inline constexpr std::size_t kChunkBytes = std::size_t{1} << kChunkShift;
inline constexpr std::uint32_t kUnitShift = 16;
inline constexpr std::uint32_t kUnitsPerChunk = std::uint32_t{1} << (kChunkShift - kUnitShift);

// The address of a byte of a window, as a word.  A device window gives
// numbers that the host cannot read, so no path of the engine reads through
// a word or does pointer arithmetic on it.
enum class AddressWord : std::uint64_t {
};

// The top bits of an address that hold a tag and name no byte (the tag
// byte): 8 on aarch64, and none on x86-64.  The other bits name the byte.
#if defined(__aarch64__)
inline constexpr std::uint32_t kTagBits = 8;
#else
inline constexpr std::uint32_t kTagBits = 0;
#endif
inline constexpr std::uint64_t kAddressMask = ~std::uint64_t{0} >> kTagBits;

// The address with no tag byte (the tag byte).  Complexity: O(1), one and
// on aarch64, and no instruction on x86-64.
[[nodiscard]] constexpr AddressWord strip_tag(AddressWord address) noexcept {
    return AddressWord{static_cast<std::uint64_t>(address) & kAddressMask};
}

// The index of a chunk in its window, from zero at the base.
struct ChunkIndexTag final {};
using ChunkIndex = ::foundation::core::Id<ChunkIndexTag, std::uint32_t>;

// The entry of a chunk in the chunk map (the owner entry).  Each value
// between none and dirty_even is the id of a heap.
enum class ChunkOwner : std::uint16_t {
    none = 0,
    // A chunk that no heap owns and whose pages the purge can take: it went
    // dirty in an even or in an odd epoch of the purge.
    dirty_even = 0xFFFD,
    dirty_odd = 0xFFFE,
    span = 0xFFFF,
};

namespace detail {

// The one builder of a BiasedChunkMap and of a WindowRecord, and the one
// writer of a WindowTable.  src/foundation/alloc/Window.cpp defines it, so
// only the window door makes a map or a record.
struct WindowRecordDoor;

}  // namespace detail

// The word of the chunk map of one window (the map read).  The empty map
// holds the word zero, and it names no window: the sentinel heap holds it
// until the init of the root.  A forged word would read each address, so
// the map holds a byte_seal of foundation/ByteSeal.h: its assignments are
// user-provided, so std::bit_cast builds no map from bytes, and its copies
// stay trivial, so a call passes it in a register.
class BiasedChunkMap final {
public:
    constexpr BiasedChunkMap() noexcept = default;
    constexpr BiasedChunkMap(BiasedChunkMap const&) noexcept = default;
    constexpr BiasedChunkMap(BiasedChunkMap&&) noexcept = default;
    constexpr BiasedChunkMap& operator=(BiasedChunkMap const&) noexcept = default;
    constexpr BiasedChunkMap& operator=(BiasedChunkMap&&) noexcept = default;
    ~BiasedChunkMap() = default;

    // The entry of the chunk of an address of the window of the map, with or
    // without a tag byte.  The caller proves that the address is inside the
    // window.  The read is an acquire load of the cell of the entry (the map
    // read).  Complexity: O(1), one shift and one load on x86-64, one
    // bit-field extract and one load on aarch64 (the tag byte).
    [[nodiscard]] ChunkOwner owner_of(AddressWord address) const noexcept {
        // The shift left drops the tag, as strip_tag does.  GCC makes this
        // form one ubfx and one load with a scaled index on aarch64.  A mask
        // gives a lsr and a ubfiz there, one more instruction.
        std::uint64_t const chunk = (static_cast<std::uint64_t>(address) << kTagBits) >> (kTagBits + kChunkShift);
        return __builtin_bit_cast(::foundation::core::Atomic<ChunkOwner> const*, word_ + (chunk << 1))->load_acquire();
    }

    [[nodiscard]] constexpr bool is_empty() const noexcept { return word_ == 0; }

    [[nodiscard]] friend constexpr bool operator==(BiasedChunkMap left, BiasedChunkMap right) noexcept {
        return left.word_ == right.word_;
    }

private:
    friend struct detail::WindowRecordDoor;

    constexpr explicit BiasedChunkMap(std::uint64_t word) noexcept : word_{word} {}

    std::uint64_t word_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

}  // namespace foundation::alloc
