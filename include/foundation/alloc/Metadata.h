#pragma once

// The records of the metadata region of a window: one ChunkMeta for each
// chunk, one SlabMeta for each unit, and the layout of the region (the
// region).
//
//   ChunkMeta                  the owner, the placement, the partition, the
//                              page kind, the role, the unit map, the built
//                              units, the decay stamp, the source word, the
//                              mark stamp, the lease cell and the dirty link
//                              of one chunk: one cache line
//   PageSet, PageBits, UnitBits
//                              the aged and the clean set, a word of a set of
//                              pages, and a set of units (the page sets)
//   ChunkFree, ChunkOwned, ChunkDirty, ChunkPurged
//                              the states of a chunk record, which the leases
//                              of foundation/alloc/RecordLease.h hold (the
//                              chunk states)
//   NoLiveSlots                the proof of the census of a chunk that no
//                              slot holds a live block
//   PagesReturned              the proof of a purge that the kernel took the
//                              frames of a chunk back
//   ChunkRecordTag, SlabRecordTag
//                              the tags of the record tables of the chunk
//                              records and of the slab records of a window
//                              (foundation/alloc/Records.h)
//   ChunkBuilt, SlabBuilt, SlabLink, ChunkView, SlabView
//                              their tokens and their views
//   BuiltUnits                 the units of a chunk whose records a start of
//                              a slab built (the voucher)
//   ChunkVoucher               the Built of the record of a chunk, from an
//                              OwnedChunk or from the Built of one of its
//                              slab records, and the Built of the record of
//                              a unit whose bit of the built units is set
//                              (the voucher)
//   run_bits, free_units_of    the bits of a run of units, and the free
//                              units of a unit map as a set, whose
//                              longest_run reads its runs (the large runs)
//   run_step, first_aligned_run
//                              the step of the starts of a run of units, and
//                              the lowest free run at a whole count of its
//                              step (the large runs)
//   SlabMeta                   the class, the free count, the summary word,
//                              the three links and the mark of its slab
//                              heap, and the bitmap of one unit: 576 bytes
//   SlabHeapId                 the id of a slab heap, and the heap mark of a
//                              record: the id of the heap that holds the
//                              slab, or none in a record of zero bytes
//   MetadataLayout::of(chunks) the offset of each section of the region of
//                              a window of that many chunks, and of each
//                              record
//   slot_at(class, offset)     the slot that starts at an offset of a slab,
//                              with no division (the slot of an offset)
//
// Region
//   No block holds a header, a link or a canary.  Each fact of the allocator
//   about a block is in one region of its own, beside the window, so a write
//   past a block cannot change the state of the allocator, and a device
//   window keeps its records in host memory.  The region has a guard of
//   kMetadataGuardBytes before its first section and after its last, and
//   three sections, each at a whole count of kMetadataStepBytes:
//     the chunk map        one ChunkOwner of 2 bytes for each chunk
//     the chunk records    one ChunkMeta of 64 bytes for each chunk
//     the slab records     one SlabMeta of 576 bytes for each unit
//   The offset of each record is a constant function of the index of its
//   chunk and of its unit.  A window of 1 TiB has 524,288 chunks: a map of
//   1 MiB, chunk records of 32 MiB and slab records of 9 GiB of address
//   space.  The kernel gives a page frame only at the first write.
//
// Records
//   A record starts as zero bytes, which is the state of a chunk or a unit
//   that no heap took: no owner, the placement 0, the partition data, base
//   pages, the free state at the generation zero, and no class.  Each
//   padding byte is a named member that stays zero.  A record lives at its
//   place in the region, so it does not copy or move, and each reader reads
//   a field in place.  So no copy of a record moves fields of mixed widths
//   through memory.
//
//   The chunk source of foundation/alloc/Window.h holds the chunk records and
//   the slab records in two record tables of foundation/alloc/RecordTable.h.
//   The index of the record of a chunk is the index of the chunk.  The index
//   of the record of a unit is the index of its chunk times kUnitsPerChunk,
//   plus the index of the unit, so the order of the indexes is the order of
//   the addresses of the units.  A medium slab is the whole chunk, so its
//   record is the one of the unit 0.
//
//   One thread writes a record: the owner heap of the chunk, or the thread
//   that takes or gives back the chunk.  A heap of a device reads and writes
//   these host records too.  The page source of the chunk owns source_word,
//   and the host source leaves it zero.  mark_stamp is the mark of a queue of
//   a device, and the host leaves it zero.
//
// Voucher
//   The start of a chunk in the chunk source builds the record of the chunk
//   before it writes the owner entry of the chunk.  The start of a slab
//   builds the record of its unit, and then sets the bit of the unit in the
//   built units of the record of its chunk.  No other door builds one of
//   them.  So an OwnedChunk, or the Built of a slab record, proves that the
//   record of the chunk is built, and a set bit of the built units proves
//   that the record of its unit is built.  ChunkVoucher gives the Builts from
//   these facts.  A heap builds the record of a unit at the start of its
//   slab, so a claim of a chunk builds no record of a unit that no slab
//   uses: a medium slab builds the record of its unit 0 only.
//
// Large runs
//   A chunk of the role large_runs holds the blocks of the classes 53 to 64,
//   each a run of whole units: 5 units for 320 KiB to 32 units for 2 MiB.
//   A run starts at a whole count of its step, the largest power of two that
//   divides its units, also behind a run of another class.  So a block of a
//   large class lies at each alignment that divides its bytes, as a slot of a
//   small or a medium slab does.
//   The unit map of its ChunkMeta has a set bit for each free unit.  The
//   SlabMeta of the first unit of a live run holds the class of the run, and
//   the record of each other unit holds the class zero.  So a release reads
//   the class at the first unit of its address, and the class zero there
//   names no live run.  The SlabMeta of the unit 0 also holds the links of
//   the chunk in a slab heap of its heap, apart from its class.
//
// Page sets
//   A heap gives the free pages of a chunk back to the kernel while the chunk
//   holds live blocks (the free pages of foundation/alloc/FreePages.h).  Two
//   sets tell which pages it can give:
//     aged    the page was free at the last step over its chunk, and no take
//             gave a block of it out since then
//     clean   the page has no frame, or the kernel can take it (the visits of
//             foundation/alloc/HeapState.h): no take gave a block of it out since
//             the kernel gave the chunk, took the page back or got the offer of it
//   A take that leaves a free slot in its slab removes each page of its blocks
//   from both sets (touch_pages).  A take that fills its slab leaves the sets as
//   they are, so a refill over many slabs asks for marks at most one time.  The
//   sets of a full slab have no meaning, and the give-back that frees its first
//   slot removes each page (forget_page_marks).  Each other give-back changes no
//   set.  A wrong bit costs memory or one call and never a live byte, because a
//   step gives only pages that the bitmap holds free.  So a page past the last
//   slot of a slab costs one call more after each time that the slab was full.
//   Clean is a fact about memory and no promise of zero bytes: an offered page keeps its
//   old bytes until the kernel takes it.  The set has two readers: a
//   step passes over a clean page, and the start of a slab copies the bits of its units.
//   An answer of the purger comes late (foundation/alloc/RunBox.h), and it can write a
//   clean bit of a full slab whose page a live block uses.  So no door can give out a
//   clean page as zero bytes, unless each writer of the set keeps that rule for each slab
//   first.  A zeroed take writes its zeros itself (foundation/os/Heap.cpp).
//
//   A small slab holds the two sets of its 16 pages in the header of its
//   record.  A medium slab has 512 pages.  Its slots use at most the first
//   kMediumBitmapWords words of the bitmap, so its two sets are the words from
//   there on.  One word of the header says for each slab if a set can hold a page
//   (has_page_marks), so a take asks one word.  While it is zero, the words of a
//   medium slab have no meaning, and both sets are empty.  A take from a medium
//   slab does not look if its sets went empty, and the next step does.  The record
//   of a chunk holds the two sets of its 32 units, for the units that no slab
//   holds: the free units of a chunk of large runs, and the units of a chunk of
//   small slabs whose slab did not start.  A fresh chunk and a purged chunk start
//   with each unit clean, and a dirty chunk with none.
//
//   One mark of the record of a chunk tells if a free page of the chunk can have a
//   frame (can_hold_free_frames).  A step looks only at a chunk with the mark, so a
//   heap with many live blocks and few gives has a short step.  Each give-back into
//   the chunk sets the mark, and so does the take of a dirty chunk.  A step ends it
//   when it leaves no page that is free and not clean.  A give-back writes the mark
//   on a cache line that its check of the slab read.
//
// Box marks
//   A box of a heap can hold free pages of a slab while the purger gives them back
//   (foundation/alloc/RunBox.h).  A take of a block on such a page has to take the page
//   out of the box first.  The header of each slab has one bit for each box, which a
//   take reads on a line that it reads anyway.  The rule is: while an open box holds a
//   page of the slab, the bit of the box is set.  A box is open until its runs have an
//   answer.  A bit of a box that is not open costs one compare, and a bit of an open box
//   with no such page costs one take a look at the boxes.  A page of an open box with no
//   bit would lose a live block, so each writer keeps the rule:
//     the slice that fills a box sets its bit in each slab of the runs
//     the start of a slab takes the bits of its chunk over
//     a take that looked at the boxes writes the exact bits of its slab
//     the read of an answer clears the bit in each slab of the runs, which end there
//   The start of a class in an empty slab leaves the bits.  The record of a chunk has the
//   same bits for its units that no slab holds.
//
// Class of an address
//   A block that foreign code holds goes back by its address alone, on each thread.  The records of its chunk then
//   give its class.  The unit 0 tells the kind of the chunk: a medium class there names a medium slab, which is the
//   whole chunk.  In each other chunk, the record of the unit of the address has the class.
//   Each chunk with an owner has the record of its unit 0: a medium slab is the unit 0, the first small slab of a chunk
//   starts there, and a chunk of large runs builds each record at its start.  The record of the unit of a live block
//   stands too, and its class does not change while the block lives.  A small slab in the unit 0 can get another class
//   at that time, and a run there can end.  Each of these values is no medium class, so the answer stays the same.
//
// This header is in the layer F0_primitives of utils/rule-table.txt.  It
// holds plain arrays and includes no core/Array.h, because core/Array.h
// includes core/Heap.h, and the allocation door of core/Heap.h reads the
// headers of foundation/alloc.

#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/RecordLease.h>
#include <foundation/alloc/Records.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The partition of a chunk.  Each partition takes its extents apart from the
// others.  The zero value is data, the state of a record that no heap took.
enum class Partition : std::uint8_t {
    data = 0,
    pointer = 1,
    untrusted = 2,
    secret = 3,
};

// The pages of a chunk: base pages, or one huge page.
enum class ChunkPageKind : std::uint8_t {
    base = 0,
    huge = 1,
};

// The use of a chunk by its heap.  The zero value is slabs, the state of a
// record that no heap took: a small or a medium slab, which the class of the
// record of its unit 0 tells apart.  A chunk of large runs holds runs of
// units of the classes 53 to 64, and its unit map holds its free units.
enum class ChunkRole : std::uint8_t {
    slabs = 0,
    large_runs = 1,
};

// The placement of a chunk: a NUMA node of the host, or a placement that the
// page source of a device names.
struct PlacementIdTag final {};
using PlacementId = ::foundation::core::Id<PlacementIdTag, std::uint16_t>;

// The free units of a chunk of large runs, one bit for each unit.  A set bit
// is a free unit.
enum class UnitMap : std::uint32_t {
};

// The map with each unit free.
inline constexpr UnitMap kAllUnitsFree{~std::uint32_t{0}};

// The bits of a run of units units from the unit start, which lies in the
// chunk with the run.  Complexity: O(1).
[[nodiscard]] constexpr std::uint32_t run_bits(UnitIndex start, std::uint32_t units) noexcept {
    // The sum is a word of 64 bits, so it does not wrap.
    CRUCIBLE_FATAL_INVARIANT(units != 0 && start.raw() + units <= kUnitsPerChunk);
    return (~std::uint32_t{0} >> (kUnitsPerChunk - units)) << start.raw();
}

// The step of the starts of a run of units units: the largest power of two
// that divides the count, 1 to 32.  A run at a whole count of its step starts
// at each alignment that divides the bytes of the run, because the chunk starts
// at 2 MiB (the large runs).  Complexity: O(1).
[[nodiscard]] constexpr std::uint32_t run_step(std::uint32_t units) noexcept {
    CRUCIBLE_FATAL_INVARIANT(units != 0 && units <= kUnitsPerChunk);
    return units & (std::uint32_t{0} - units);
}

// The lowest run of units free units of the map that starts at a whole count
// of its step, or none.  Complexity: O(32 / run_step(units)).
[[nodiscard]] constexpr ::foundation::core::Option<UnitIndex> first_aligned_run(UnitMap map,
                                                                                std::uint32_t units) noexcept {
    std::uint32_t const free = static_cast<std::uint32_t>(map);
    std::uint32_t const step = run_step(units);
    for (std::uint32_t first = 0; first + units <= kUnitsPerChunk; first += step) {
        UnitIndex const start = UnitIndex::check(first).expect("the loop keeps the run in the chunk");
        std::uint32_t const bits = run_bits(start, units);
        if ((free & bits) == bits) return ::foundation::core::some(start);
    }
    return ::foundation::core::none;
}

// The free units of a chunk of large runs, as a set of the units of a chunk.
using FreeUnits = ::foundation::core::BitSet<kUnitsPerChunk, UnitIndex>;

// The free units of the map.  longest_run of the set gives the length that
// files the chunk in its slab heap.  Each word of 32 bits holds only units of
// a chunk, so the set takes each map.  Complexity: O(1).
[[nodiscard]] constexpr FreeUnits free_units_of(UnitMap map) noexcept {
    return ::foundation::core::mint_bit_set_from_bits<kUnitsPerChunk, UnitIndex>(static_cast<std::uint32_t>(map))
        .expect("a unit map holds the bits of the units of one chunk");
}

// The epoch of the dirty generations of the chunk source at the last release
// of the chunk, or at the last refused decommit of the chunk (the dirty
// chunks and the purge of foundation/alloc/Window.h).  The purge and a census
// read it, and no edge reads it.
enum class DecayStamp : std::uint64_t {
};

// The most refused decommits that the count of a chunk holds (the back-off of
// the purge).
inline constexpr std::uint8_t kMostPurgeRefusals = 6;

// The refused decommits of a dirty chunk since its last take or its last
// purge (the back-off of the purge of foundation/alloc/Window.h).  A purge
// skips a chunk with r refusals until 2^(r - 1) flips passed since its
// stamp, so the wait doubles with each refusal.  The count saturates at
// kMostPurgeRefusals, so the wait stops at 2^(kMostPurgeRefusals - 1) = 32
// periods.  The zero image is no refusal.
enum class PurgeRefusals : std::uint8_t {
};

// The count after one more refused decommit, which stays at
// kMostPurgeRefusals once it is there.
[[nodiscard]] constexpr PurgeRefusals refused_once_more(PurgeRefusals refusals) noexcept {
    std::uint8_t count = static_cast<std::uint8_t>(refusals);
    if (count < kMostPurgeRefusals) ++count;
    return PurgeRefusals{count};
}

// The flips that a chunk with the refusals waits from its stamp before the
// next try of its decommit: 0 with no refusal, else 2^(refusals - 1).
[[nodiscard]] constexpr std::uint32_t backoff_flips(PurgeRefusals refusals) noexcept {
    std::uint8_t const count = static_cast<std::uint8_t>(refusals);
    return count == 0 ? std::uint32_t{0} : std::uint32_t{1} << (count - 1);
}

// The word of the page source of the chunk, such as the grant index of a
// device.  The host source leaves it zero.
enum class SourceWord : std::uint64_t {
};

// The mark of the last queue of a device that used the chunk.  The host
// leaves it zero.
enum class MarkStamp : std::uint64_t {
};

// The units of a chunk whose records a start of a slab built, one bit for
// each unit (the voucher).  A set bit is a built record.
enum class BuiltUnits : std::uint32_t {
};

// The base page of the host, and its count in a unit and in a chunk (the page
// sets).
inline constexpr std::uint32_t kPageShift = 12;
inline constexpr std::uint32_t kPagesPerUnit = std::uint32_t{1} << (kUnitShift - kPageShift);
inline constexpr std::uint32_t kPagesPerChunk = std::uint32_t{1} << (kChunkShift - kPageShift);

// A page of a chunk, and a page of a slab, which counts from the first byte of
// the slab.
using ChunkPageIndex = ::foundation::core::Index<kPagesPerChunk>;

// The two sets of the pages of a slab and of the units of a chunk (the page
// sets).
enum class PageSet : std::uint8_t {
    aged = 0,
    clean = 1,
};

// One word of a set of pages: bit k is the page k of the word.
enum class PageBits : std::uint64_t {
};

// The words of a set of the pages of a medium slab, and the index of one.  A
// small slab has the word 0 only, with 16 bits.
inline constexpr std::size_t kPageSetWords = kPagesPerChunk / 64;
using PageWordIndex = ::foundation::core::Index<kPageSetWords>;

// A set of the pages of a medium slab: bit k of the word w is the page 64 * w + k.
struct PageWords final {
    PageBits words[kPageSetWords]{};

    // The pages of the set in a unit, from bit 0 on.  Complexity: O(1).
    [[nodiscard]] constexpr std::uint32_t of_unit(UnitIndex unit) const noexcept {
        std::uint64_t const word = static_cast<std::uint64_t>(words[unit.raw() / kUnitsPerWord]);
        return ::foundation::core::wrapping_narrow<std::uint16_t>(word >> shift_of_(unit));
    }
    // Makes the low 16 bits of pages the pages of the set in a unit.  Complexity: O(1).
    constexpr void set_unit(UnitIndex unit, std::uint32_t pages) noexcept {
        PageBits& word = words[unit.raw() / kUnitsPerWord];
        std::uint64_t const others = static_cast<std::uint64_t>(word) & ~(kPagesOfUnit << shift_of_(unit));
        word = PageBits{others | (std::uint64_t{pages} & kPagesOfUnit) << shift_of_(unit)};
    }
    // Adds the pages from first up to end.  A first at or after end adds none.  Complexity: the words
    // that hold the pages.
    constexpr void add_run(std::uint64_t first, std::uint64_t end) noexcept {
        CRUCIBLE_FATAL_INVARIANT(end <= kPagesPerChunk);
        while (first < end) {
            std::uint64_t const next_word = (first | 63U) + 1;
            std::uint64_t const next = next_word < end ? next_word : end;
            PageBits& word = words[first >> 6];
            std::uint64_t const added = (~std::uint64_t{0} >> (64 - (next - first))) << (first & 63U);
            word = PageBits{static_cast<std::uint64_t>(word) | added};
            first = next;
        }
    }

private:
    static constexpr std::size_t kUnitsPerWord = 64 / kPagesPerUnit;
    static constexpr std::uint64_t kPagesOfUnit = (std::uint64_t{1} << kPagesPerUnit) - 1;

    [[nodiscard]] static constexpr std::size_t shift_of_(UnitIndex unit) noexcept {
        return unit.raw() % kUnitsPerWord * kPagesPerUnit;
    }
};

// The boxes of the heap that can hold a page of a slab or of the units of a chunk with no slab: bit k is
// the box k (the box marks).
enum class BoxMarks : std::uint8_t {
};
[[nodiscard]] constexpr BoxMarks with_marks(BoxMarks marks, BoxMarks added) noexcept {
    std::uint32_t const bits = static_cast<std::uint32_t>(marks) | static_cast<std::uint32_t>(added);
    return BoxMarks{::foundation::core::wrapping_narrow<std::uint8_t>(bits)};
}
[[nodiscard]] constexpr BoxMarks without_marks(BoxMarks marks, BoxMarks removed) noexcept {
    std::uint32_t const bits = static_cast<std::uint32_t>(marks) & ~static_cast<std::uint32_t>(removed);
    return BoxMarks{::foundation::core::wrapping_narrow<std::uint8_t>(bits)};
}
[[nodiscard]] constexpr BoxMarks common_marks(BoxMarks left, BoxMarks right) noexcept {
    std::uint32_t const bits = static_cast<std::uint32_t>(left) & static_cast<std::uint32_t>(right);
    return BoxMarks{::foundation::core::wrapping_narrow<std::uint8_t>(bits)};
}

// A set of the units of a chunk: bit k is the unit k.
enum class UnitBits : std::uint32_t {
};

// The set with each unit.
inline constexpr UnitBits kEachUnit{~std::uint32_t{0}};

class ChunkMeta;
class SlabMeta;
class ChunkVoucher;
class NoLiveSlots;
class PagesReturned;

namespace detail {

// The door of the chunk source to the built units of a chunk record (the
// voucher).  Its two doors are protected, and the chunk source of
// foundation/alloc/Window.h derives from it, so only the start of a slab
// sets a bit, and only the take of a dirty chunk clears them for the new
// life of the chunk.  A class outside the base cannot name a class of
// detail, by the rule owners.
class BuiltUnitsMint {
protected:
    static constexpr void mark_built_(ChunkMeta& meta, UnitIndex unit) noexcept;
    static constexpr void clear_built_(ChunkMeta& meta) noexcept;
};

// The door of the chunk source to the dirty chunks (the chunk states): the
// proof of the census, the proof of a decommit, the record of a chunk at rest,
// and the dirty link of a chunk record for the stacks of the source.  Its four
// doors are protected, and the chunk source of foundation/alloc/Window.h
// derives from it, so only the release of a chunk makes a NoLiveSlots, only the
// purge makes a PagesReturned, and only the stacks of a source link a record.
class DirtyChunkDoor {
protected:
    [[nodiscard]] static constexpr NoLiveSlots census_proof_(ChunkIndex chunk) noexcept;
    [[nodiscard]] static constexpr PagesReturned pages_proof_(ChunkIndex chunk) noexcept;
    [[nodiscard]] static constexpr auto record_at_rest_(ChunkIndex chunk) noexcept;
    [[nodiscard]] static consteval auto dirty_link_() noexcept;
};

}  // namespace detail

// The states of a chunk record (the chunk states).  A record starts free:
// no heap owns its chunk.  One life of a chunk is one owner.  The start of
// a chunk takes the record from free to owned, and the owner heap keeps the
// chunk by its address, so the owned lease waits parked in the record.  A
// hand-over to another heap ends the life of the giver with its OwnedChunk,
// which steps the generation of the record, and starts a life for the
// taker.  So a proof of the giver names an ended life.  The owned state
// stays on the thread of its owner.
//   A chunk with no live slot goes from owned to dirty, with the proof
// NoLiveSlots of the census of the chunk source.  A dirty chunk keeps its
// committed pages and waits parked on the stack of a node, and a purge thread
// can change it there, so the dirty state crosses threads.  The take of a
// dirty chunk ends its life, and a heap starts a new one.
//   The purge gives the pages of a dirty chunk back to the kernel, with the
// proof PagesReturned of the decommit, and the chunk goes from dirty to
// purged at its place on the stack.  A purged chunk keeps its range reserved
// and its pages read zero.  Its take ends its life too.  The entry of the
// chunk in the chunk map decides between a take and the purge of one chunk
// (the chunks at rest of foundation/alloc/Purge.h).
struct ChunkFree final {};
struct[[= ::foundation::transfer::not_sendable{}]] ChunkOwned final {};
struct[[= ::foundation::transfer::sendable{}]] ChunkDirty final {};
struct[[= ::foundation::transfer::sendable{}]] ChunkPurged final {};

// The proof that no slot of a chunk holds a live block (the chunk states):
// each built slab of the chunk holds each of its slots free, or each unit of
// a chunk of large runs is free.  Only the census of the chunk source makes
// one, from the records of the chunk, and the release of the chunk takes it
// in the same call, so no allocation runs between the census and the edge.
// It names its chunk.  A byte_seal keeps std::bit_cast from building one out
// of bytes.
class[[= ::foundation::transfer::not_sendable{}]] NoLiveSlots final {
public:
    [[nodiscard]] constexpr ChunkIndex chunk() const noexcept { return ChunkIndex{chunk_}; }

private:
    friend class detail::DirtyChunkDoor;

    constexpr explicit NoLiveSlots(ChunkIndex chunk) noexcept : chunk_{chunk.raw()} {}

    std::uint32_t chunk_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The proof that the kernel took the frames of a chunk back (the chunk
// states): a decommit with MADV_DONTNEED of a run that holds the chunk gave
// no refusal.  Only the purge of the chunk source makes one, after the
// decommit and in the same call.  It names its chunk.  A byte_seal keeps
// std::bit_cast from building one out of bytes.
class[[= ::foundation::transfer::not_sendable{}]] PagesReturned final {
public:
    [[nodiscard]] constexpr ChunkIndex chunk() const noexcept { return ChunkIndex{chunk_}; }

private:
    friend class detail::DirtyChunkDoor;

    constexpr explicit PagesReturned(ChunkIndex chunk) noexcept : chunk_{chunk.raw()} {}

    std::uint32_t chunk_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The tags of the two record tables of a window (the records).  ChunkVoucher
// is the voucher of each (the voucher).  The tag of the chunk records names
// the chunk states and their edges.
struct ChunkRecordTag final {
    using voucher = ChunkVoucher;
    using states = StateList<ChunkFree, ChunkOwned, ChunkDirty, ChunkPurged>;
    using edges = EdgeList<Edge<ChunkFree, ChunkOwned>, Edge<ChunkOwned, ChunkFree, OwnedChunk>,
                           Edge<ChunkOwned, ChunkDirty, NoLiveSlots>, Edge<ChunkDirty, ChunkFree>,
                           Edge<ChunkDirty, ChunkPurged, PagesReturned>, Edge<ChunkPurged, ChunkFree>>;
};
struct SlabRecordTag final {
    using voucher = ChunkVoucher;
};

// The Built of a chunk record and of a slab record, a link of a slab heap
// (foundation/alloc/SlabHeap.h), and the views of the two tables.  A link
// holds the index of a slab record plus one, or none, so a record of zero
// bytes is in no slab heap.
using ChunkBuilt = Built<ChunkMeta, ChunkRecordTag>;
using SlabBuilt = Built<SlabMeta, SlabRecordTag>;
using SlabLink = RecordLink<SlabMeta, SlabRecordTag>;
using ChunkView = RecordView<ChunkMeta, ChunkRecordTag>;
using SlabView = RecordView<SlabMeta, SlabRecordTag>;

// The record of one chunk (the records): one cache line.  Each read gives a
// field by value, and each write sets one field, so no caller holds the
// address of a field.  The lease cell is the one field that a caller reaches
// in place: only the edges of the leases write it (the chunk states).
class alignas(64) ChunkMeta final {
public:
    constexpr ChunkMeta() noexcept = default;
    ChunkMeta(ChunkMeta const&) = delete("a record lives at its place in the region: read its fields in place");
    ChunkMeta& operator=(ChunkMeta const&) = delete("a record lives at its place in the region");

    [[nodiscard]] constexpr ChunkOwner owner() const noexcept { return owner_; }
    [[nodiscard]] constexpr PlacementId placement() const noexcept { return placement_; }
    [[nodiscard]] constexpr Partition partition() const noexcept { return partition_; }
    [[nodiscard]] constexpr ChunkPageKind page_kind() const noexcept { return page_kind_; }
    [[nodiscard]] constexpr ChunkRole role() const noexcept { return role_; }
    [[nodiscard]] constexpr UnitMap free_units() const noexcept { return free_units_; }
    [[nodiscard]] constexpr BuiltUnits built_units() const noexcept { return built_units_; }
    [[nodiscard]] constexpr DecayStamp decay_stamp() const noexcept { return decay_stamp_; }
    [[nodiscard]] constexpr PurgeRefusals purge_refusals() const noexcept { return purge_refusals_; }
    [[nodiscard]] constexpr SourceWord source_word() const noexcept { return source_word_; }
    [[nodiscard]] constexpr MarkStamp mark_stamp() const noexcept { return mark_stamp_; }
    // The aged or the clean units that no slab holds (the page sets).
    [[nodiscard]] constexpr UnitBits unit_set(PageSet set) const noexcept {
        return set == PageSet::aged ? aged_units_ : clean_units_;
    }

    // The state word of the record (the chunk states), for LeasedRecord of
    // foundation/alloc/RecordLease.h.  A reader asks it is_in<State>().
    [[nodiscard]] LeaseCell<ChunkRecordTag>& state() noexcept { return lease_; }
    [[nodiscard]] LeaseCell<ChunkRecordTag> const& state() const noexcept { return lease_; }

    // The generation of the life of the chunk, for CountsLives of
    // foundation/alloc/Records.h.  One acquire load.
    [[nodiscard]] LiveGeneration live_generation() const noexcept { return lease_.live_generation(); }

    constexpr void set_owner(ChunkOwner owner) noexcept { owner_ = owner; }
    constexpr void set_placement(PlacementId placement) noexcept { placement_ = placement; }
    constexpr void set_partition(Partition partition) noexcept { partition_ = partition; }
    constexpr void set_page_kind(ChunkPageKind page_kind) noexcept { page_kind_ = page_kind; }
    constexpr void set_role(ChunkRole role) noexcept { role_ = role; }
    constexpr void set_free_units(UnitMap free_units) noexcept { free_units_ = free_units; }
    constexpr void set_decay_stamp(DecayStamp decay_stamp) noexcept { decay_stamp_ = decay_stamp; }
    constexpr void set_purge_refusals(PurgeRefusals purge_refusals) noexcept { purge_refusals_ = purge_refusals; }
    constexpr void set_source_word(SourceWord source_word) noexcept { source_word_ = source_word; }
    constexpr void set_mark_stamp(MarkStamp mark_stamp) noexcept { mark_stamp_ = mark_stamp; }
    constexpr void set_unit_set(PageSet set, UnitBits units) noexcept {
        (set == PageSet::aged ? aged_units_ : clean_units_) = units;
    }
    // Removes the units of a run or of a slab that starts from both sets, and
    // tells if each of them was clean (the page sets).  Complexity: O(1).
    constexpr bool take_units(std::uint32_t units) noexcept {
        bool const is_clean = (static_cast<std::uint32_t>(clean_units_) & units) == units;
        aged_units_ = UnitBits{static_cast<std::uint32_t>(aged_units_) & ~units};
        clean_units_ = UnitBits{static_cast<std::uint32_t>(clean_units_) & ~units};
        return is_clean;
    }

    // True for a chunk of small slabs whose each built slab is empty, so no block
    // of the chunk is live (the empty chunks of foundation/alloc/HeapState.h).  A
    // chunk with no built slab gives false.
    [[nodiscard]] constexpr bool holds_only_empty_slabs() const noexcept {
        auto const built = static_cast<std::uint32_t>(built_units_);
        return built != 0 && ::foundation::core::popcount(built) == int{empty_slabs_};
    }
    // The count of the slabs of a chunk of small slabs in the slab heap of the
    // empty slabs.  Only the owner heap counts, at each entry and at each exit.
    constexpr void add_empty_slab() noexcept {
        CRUCIBLE_FATAL_INVARIANT(empty_slabs_ < kUnitsPerChunk);
        ++empty_slabs_;
    }
    constexpr void remove_empty_slab() noexcept {
        CRUCIBLE_FATAL_INVARIANT(empty_slabs_ != 0);
        --empty_slabs_;
    }
    // A new life of the chunk starts with no slab.
    constexpr void clear_empty_slabs() noexcept { empty_slabs_ = 0; }

    // False only when each free page of the chunk is clean, so a page step has nothing to
    // find in it (the page sets).
    [[nodiscard]] constexpr bool can_hold_free_frames() const noexcept { return can_hold_free_frames_; }
    constexpr void note_free_frames() noexcept { can_hold_free_frames_ = true; }
    constexpr void forget_free_frames() noexcept { can_hold_free_frames_ = false; }

    // The boxes that can hold a page of a unit with no slab (the box marks).
    [[nodiscard]] constexpr BoxMarks box_marks() const noexcept { return box_marks_; }
    constexpr void set_box_marks(BoxMarks marks) noexcept { box_marks_ = marks; }

private:
    friend class detail::BuiltUnitsMint;
    friend class detail::DirtyChunkDoor;

    ChunkOwner owner_{ChunkOwner::none};
    PlacementId placement_{0};
    Partition partition_{Partition::data};
    ChunkPageKind page_kind_{ChunkPageKind::base};
    ChunkRole role_{ChunkRole::slabs};
    std::uint8_t head_spare_{};
    UnitMap free_units_{};
    BuiltUnits built_units_{};
    DecayStamp decay_stamp_{};
    SourceWord source_word_{};
    MarkStamp mark_stamp_{};
    LeaseCell<ChunkRecordTag> lease_{};
    // The link of the record on a dirty stack of the chunk source, which
    // only the stack writes.
    ::foundation::core::Atomic<RecordLink<ChunkMeta, ChunkRecordTag>> dirty_link_{};
    // The aged and the clean units that no slab holds, which only the owner heap and the
    // take of the chunk write (the page sets).  The two sets do not lie side by side.
    // GCC makes one vector update of two such words in take_units, which has three
    // instructions more than the update of each word.
    UnitBits aged_units_{};
    // The refused decommits of the chunk while it is dirty, which only the
    // purger and the take write (the back-off of the purge).
    PurgeRefusals purge_refusals_{};
    // The slabs of a chunk of small slabs that are empty (add_empty_slab).
    std::uint8_t empty_slabs_ = 0;
    // The mark of the page steps, which only the owner heap and the take of the chunk
    // write (the page sets).
    bool can_hold_free_frames_ = false;
    // The boxes with a page of a unit that no slab holds, which only the owner heap and the take of the
    // chunk write (the box marks).
    BoxMarks box_marks_{};
    UnitBits clean_units_{};
};

constexpr void detail::BuiltUnitsMint::mark_built_(ChunkMeta& meta, UnitIndex unit) noexcept {
    meta.built_units_ = BuiltUnits{static_cast<std::uint32_t>(meta.built_units_) | (std::uint32_t{1} << unit.raw())};
}

constexpr void detail::BuiltUnitsMint::clear_built_(ChunkMeta& meta) noexcept { meta.built_units_ = BuiltUnits{}; }

constexpr NoLiveSlots detail::DirtyChunkDoor::census_proof_(ChunkIndex chunk) noexcept { return NoLiveSlots{chunk}; }

constexpr PagesReturned detail::DirtyChunkDoor::pages_proof_(ChunkIndex chunk) noexcept { return PagesReturned{chunk}; }

consteval auto detail::DirtyChunkDoor::dirty_link_() noexcept { return &ChunkMeta::dirty_link_; }

// The count of the words of the bitmap of a slab: 4096 slots of the smallest
// class in one unit.
inline constexpr std::size_t kSlabBitmapWords = kSlabUnitBytes / kSlotStepBytes / 64;

// The index of a word of the bitmap of a slab.
using BitmapWordIndex = ::foundation::core::Index<kSlabBitmapWords>;

// The words of the bitmap that the slots of a medium slab can use.  The two page
// sets of the slab follow them (the page sets).  The check file of this header
// holds that each medium class has at most this many words of slots.
inline constexpr std::size_t kMediumBitmapWords = 8;

// The words of the bitmap that hold the slots of a slab of the class.
[[nodiscard]] constexpr std::size_t slot_words_of(SizeClass size_class) noexcept {
    return slab_kind_of(size_class) == SlabKind::small ? kSlabBitmapWords : kMediumBitmapWords;
}

// The words of a page set of a slab of the kind small or medium.
[[nodiscard]] constexpr std::size_t page_words_of(SlabKind kind) noexcept {
    return kind == SlabKind::small ? std::size_t{1} : kPageSetWords;
}

// The free slots of a slab: at most 4096.
using SlabSlotCount = ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint16_t>;

// One word of the bitmap of a slab: bit k is set when slot k of the word is
// free.
enum class SlotBits : std::uint64_t {
};

// The summary of a slab: bit k is set when word k of the bitmap holds a free
// slot.
enum class SummaryBits : std::uint64_t {
};

// The id of a slab heap (foundation/alloc/SlabHeap.h), and the heap mark of a
// slab record: the id of the heap that holds the slab.  The zero byte is
// none, which names no heap, so a record of zero bytes is in no heap.  Each
// other byte names one heap of a HeapState, and a test names its own heaps.
enum class SlabHeapId : std::uint8_t {
    none,
};

// The record of one unit (the records): a header of one cache line and a
// bitmap of 512 bytes.  A set bit is a free slot.  Bit k of the summary word
// is set when word k of the bitmap holds a free slot.  The class of a unit
// with no slab is zero, which names no class.
//
// The three links are the place of the slab in one slab heap of its owner
// (foundation/alloc/SlabHeap.h): its first child, its next sibling, and its
// last sibling or its parent.  The heap mark is the id of the heap that holds
// the slab, so a lone root, which has no link, still reads as a slab of its
// heap, and a slab of one heap reads as no slab of another.  Only SlabHeap
// writes the mark.  The links and the mark are named fields in the spare
// bytes of the header, so the record keeps its size and each field before
// them keeps its offset (the decision of 2026-11-21).
class alignas(64) SlabMeta final {
public:
    constexpr SlabMeta() noexcept = default;
    SlabMeta(SlabMeta const&) = delete("a record lives at its place in the region: read its fields in place");
    SlabMeta& operator=(SlabMeta const&) = delete("a record lives at its place in the region");

    // The class of the slab, or none for a unit with no slab or a free run:
    // the decode of the byte of the record.  Only the owner of the chunk reads it here.
    [[nodiscard]] constexpr ::foundation::core::Option<SizeClass> size_class() const noexcept {
        return SizeClass::check(size_class_);
    }
    // The same for each thread, also while the owner of the chunk writes the byte (the class of an address).
    [[nodiscard]] ::foundation::core::Option<SizeClass> shared_size_class() const noexcept {
        return SizeClass::check(
            ::foundation::core::detail::load_word<::foundation::core::detail::WordOrder::acquire>(size_class_));
    }
    // True when the slab holds the class: one compare of the byte of the
    // record with the number of the class, and no decode.  Only
    // set_size_class writes the byte with a class, and clear_size_class
    // writes zero, which names no class, so the compare holds no check of the
    // byte.  The check of a release reads it once for each slab.
    [[nodiscard]] constexpr bool holds_class(SizeClass size_class) const noexcept {
        return size_class_ == size_class.number;
    }
    [[nodiscard]] constexpr SlabSlotCount free_count() const noexcept { return SlabSlotCount{free_count_}; }
    [[nodiscard]] constexpr SummaryBits summary() const noexcept { return summary_; }
    [[nodiscard]] constexpr SlotBits bitmap_word(BitmapWordIndex word) const noexcept { return bitmap_[word.raw()]; }
    [[nodiscard]] constexpr SlabLink heap_child() const noexcept { return heap_child_; }
    [[nodiscard]] constexpr SlabLink heap_next() const noexcept { return heap_next_; }
    [[nodiscard]] constexpr SlabLink heap_prev() const noexcept { return heap_prev_; }
    [[nodiscard]] constexpr SlabHeapId heap_mark() const noexcept { return heap_mark_; }
    // The word of the aged or of the clean pages of a slab of the kind (the page
    // sets).  A small slab has the word 0 only.
    [[nodiscard]] constexpr PageBits page_word(PageSet set, SlabKind kind, PageWordIndex word) const noexcept {
        if (kind == SlabKind::small) {
            std::uint32_t const pages =
                set == PageSet::aged ? page_marks_ & kEachSmallPage : page_marks_ >> kPagesPerUnit;
            return PageBits{std::uint64_t{pages}};
        }
        if (page_marks_ == 0) return PageBits{};
        return PageBits{static_cast<std::uint64_t>(bitmap_[page_word_place_(set, word)])};
    }
    // False only when both page sets of the slab are empty, so a take has no page to
    // remove (the page sets).  A slab in steady use has both empty until the next
    // step of its heap.  Complexity: O(1), one load.
    [[nodiscard]] constexpr bool has_page_marks() const noexcept { return page_marks_ != 0; }
    // False only when both page sets are empty and no box holds a page of the slab (the box marks), so a take
    // has nothing to do for a page.  Complexity: O(1), one load of 8 bytes and one compare.
    [[nodiscard]] constexpr bool has_marks() const noexcept {
        return (std::uint64_t{page_marks_} | std::uint64_t{box_marks_} << 32) != 0;
    }

    constexpr void set_size_class(SizeClass size_class) noexcept { set_class_number_(size_class.number); }
    // Writes the byte zero, which names no class: the unit of a free run.
    constexpr void clear_size_class() noexcept { set_class_number_(0); }
    constexpr void set_free_count(SlabSlotCount free_count) noexcept { free_count_ = free_count.raw(); }
    constexpr void set_summary(SummaryBits summary) noexcept { summary_ = summary; }
    constexpr void set_bitmap_word(BitmapWordIndex word, SlotBits bits) noexcept { bitmap_[word.raw()] = bits; }
    constexpr void set_heap_child(SlabLink child) noexcept { heap_child_ = child; }
    constexpr void set_heap_next(SlabLink next) noexcept { heap_next_ = next; }
    constexpr void set_heap_prev(SlabLink prev) noexcept { heap_prev_ = prev; }
    constexpr void set_page_word(PageSet set, SlabKind kind, PageWordIndex word, PageBits pages) noexcept {
        if (kind == SlabKind::small) {
            auto const bits = ::foundation::core::wrapping_narrow<std::uint16_t>(static_cast<std::uint64_t>(pages));
            std::uint32_t const shift = set == PageSet::aged ? 0 : kPagesPerUnit;
            page_marks_ = (page_marks_ & ~(kEachSmallPage << shift)) | (std::uint32_t{bits} << shift);
            return;
        }
        start_medium_sets_();
        bitmap_[page_word_place_(set, word)] = SlotBits{static_cast<std::uint64_t>(pages)};
        settle_medium_marks_();
    }
    // Each word of the aged or of the clean pages of a medium slab (the page sets).
    // Complexity: kPageSetWords loads.
    [[nodiscard]] constexpr PageWords medium_pages(PageSet set) const noexcept {
        PageWords pages{};
        if (page_marks_ == 0) return pages;
        std::size_t place = page_word_place_(set, PageWordIndex::mask(0));
        for (PageBits& word : pages.words)
            word = PageBits{static_cast<std::uint64_t>(bitmap_[place++])};
        return pages;
    }
    // Writes each word of the aged or of the clean pages of a medium slab, and the marks one time.
    // Complexity: kPageSetWords stores, and the loads of both sets.
    constexpr void set_medium_pages(PageSet set, PageWords const& pages) noexcept {
        start_medium_sets_();
        std::size_t place = page_word_place_(set, PageWordIndex::mask(0));
        for (PageBits const word : pages.words)
            bitmap_[place++] = SlotBits{static_cast<std::uint64_t>(word)};
        settle_medium_marks_();
    }
    // The boxes that can hold a page of the slab (the box marks).  Complexity: O(1), one load.
    [[nodiscard]] constexpr BoxMarks box_marks() const noexcept {
        return BoxMarks{::foundation::core::wrapping_narrow<std::uint8_t>(box_marks_)};
    }
    constexpr void set_box_marks(BoxMarks marks) noexcept { box_marks_ = static_cast<std::uint32_t>(marks); }
    // Makes both page sets empty: each page of the slab held a block since the last
    // step (the page sets).  Complexity: O(1), one store.
    constexpr void forget_page_marks() noexcept { page_marks_ = 0; }

    // Removes the pages from first to last from both sets: a take gives out a
    // block that lies in them (the page sets).  first is at most last.
    // Complexity: O(1) for a small slab, and one turn for each word of the pages for a
    // medium one.
    constexpr void touch_pages(SlabKind kind, ChunkPageIndex first, ChunkPageIndex last) noexcept {
        std::uint32_t const low = ::foundation::core::wrapping_narrow<std::uint32_t>(first.raw());
        std::uint32_t const high = ::foundation::core::wrapping_narrow<std::uint32_t>(last.raw());
        if (kind == SlabKind::small) {
            // The pages of a small slab lie below 16, so the shift stays below 32,
            // and the bits of the pages lie in the half of the aged set.  The
            // product puts them into both halves.
            std::uint32_t const touched = (std::uint32_t{2} << (high & 15U)) - (std::uint32_t{1} << (low & 15U));
            page_marks_ &= ~(touched * ((std::uint32_t{1} << kPagesPerUnit) + 1));
            return;
        }
        if (page_marks_ == 0) return;
        for (std::uint32_t word = low >> 6; word <= high >> 6; ++word) {
            std::uint64_t touched = ~std::uint64_t{0};
            if (word == low >> 6) touched &= ~std::uint64_t{0} << (low & 63U);
            if (word == high >> 6) touched &= ~std::uint64_t{0} >> (63U - (high & 63U));
            PageWordIndex const index = PageWordIndex::mask(word);
            keep_pages_(PageSet::aged, index, ~touched);
            keep_pages_(PageSet::clean, index, ~touched);
        }
    }

private:
    // The slab heap of foundation/alloc/SlabHeap.h, the one writer of the
    // mark.  A home owner row of utils/rule-table.txt keeps its definition in
    // that header.
    friend class SlabHeap;

    constexpr void set_heap_mark(SlabHeapId heap) noexcept { heap_mark_ = heap; }

    // The place of a word of a page set of a medium slab in the bitmap: the aged
    // pages after the words of the slots, and then the clean pages.
    [[nodiscard]] static constexpr std::size_t page_word_place_(PageSet set, PageWordIndex word) noexcept {
        return kMediumBitmapWords + (set == PageSet::aged ? 0 : kPageSetWords) + word.raw();
    }
    // Keeps only the pages of kept in the word of a page set of a medium slab.
    constexpr void keep_pages_(PageSet set, PageWordIndex word, std::uint64_t kept) noexcept {
        SlotBits& pages = bitmap_[page_word_place_(set, word)];
        pages = SlotBits{static_cast<std::uint64_t>(pages) & kept};
    }
    // Makes both sets of a medium slab empty in the bitmap, when its marks say that they are.  The
    // words have no meaning until then (the page sets).  Complexity: O(1), or 2 * kPageSetWords stores.
    constexpr void start_medium_sets_() noexcept {
        if (page_marks_ != 0) return;
        for (std::size_t place = kMediumBitmapWords; place < kMediumBitmapWords + 2 * kPageSetWords; ++place) {
            bitmap_[place] = SlotBits{};
        }
    }
    // Writes into the marks of a medium slab if one of its two sets holds a page.
    // Complexity: 2 * kPageSetWords loads.
    constexpr void settle_medium_marks_() noexcept {
        std::uint64_t held = 0;
        for (std::size_t word = kMediumBitmapWords; word < kMediumBitmapWords + 2 * kPageSetWords; ++word) {
            held |= static_cast<std::uint64_t>(bitmap_[word]);
        }
        page_marks_ = held != 0 ? 1 : 0;
    }

    // Writes the byte of the class.  Only the owner of the chunk writes it, so the reads of the owner are plain.  A thread
    // that gives a block back by its address can read it at the same time (the class of an address), so the write is
    // atomic.  On x86-64 it is the plain store.
    constexpr void set_class_number_(std::uint8_t number) noexcept {
        if consteval {
            size_class_ = number;
            return;
        }
        ::foundation::core::detail::store_word<::foundation::core::detail::WordOrder::release>(size_class_, number);
    }

    // The bits of each page of a small slab in the low half of the marks.
    static constexpr std::uint32_t kEachSmallPage = (std::uint32_t{1} << kPagesPerUnit) - 1;

    // The number of the class of the slab, or zero for none (size_class).
    std::uint8_t size_class_{0};
    std::uint8_t class_padding_{0};
    std::uint16_t free_count_{0};
    std::uint32_t count_padding_{0};
    SummaryBits summary_{};
    SlabLink heap_child_{};
    SlabLink heap_next_{};
    SlabLink heap_prev_{};
    SlabHeapId heap_mark_{SlabHeapId::none};
    std::uint8_t mark_padding_[3]{};
    // The marks of the pages (the page sets).  A small slab holds its aged pages in
    // the low half and its clean pages in the high half, one bit for each page.  A
    // medium slab holds its sets in the bitmap, and 1 here while one of them can hold
    // a page, else 0.  So one load tells a take that no page has a mark.
    std::uint32_t page_marks_{0};
    // The bits of BoxMarks (the box marks).  The word fills the 8 bytes of the marks, so one compare tells a
    // take that the slab has none of the two (has_marks).
    std::uint32_t box_marks_{0};
    std::uint8_t spare_[24]{};
    SlotBits bitmap_[kSlabBitmapWords]{};
};

inline constexpr std::size_t kChunkMetaBytes = 64;
inline constexpr std::size_t kSlabMetaBytes = 576;

// The voucher of the chunk records and of the slab records of a window (the
// voucher).
class ChunkVoucher final : ::foundation::NoObject<ChunkVoucher> {
public:
    // The record of an owned chunk, and the record of the chunk of a slab.
    // Complexity: O(1), at most one shift.
    [[nodiscard]] static constexpr ChunkBuilt chunk_of(OwnedChunk chunk) noexcept {
        return ChunkBuilt{chunk.chunk().raw()};
    }
    [[nodiscard]] static constexpr ChunkBuilt chunk_of(SlabBuilt slab) noexcept {
        return ChunkBuilt{slab.index().raw() / kUnitsPerChunk};
    }

    // The record of a unit of the chunk, when the built units of the record
    // of the chunk hold its bit, or none.  The chunks are the view of the
    // chunk records of the window of the chunk.  Complexity: O(1), one read
    // of the record of the chunk.
    [[nodiscard]] static ::foundation::core::Option<SlabBuilt> slab_of(ChunkView chunks, ChunkBuilt chunk,
                                                                       UnitIndex unit) noexcept {
        auto const built = static_cast<std::uint32_t>(chunks.at(chunk)->built_units());
        if (((built >> unit.raw()) & 1U) == 0) return ::foundation::core::none;
        return ::foundation::core::Option<SlabBuilt>::some(SlabBuilt{
            chunk.index().raw() * kUnitsPerChunk + ::foundation::core::wrapping_narrow<std::uint32_t>(unit.raw())});
    }

    // The class of the block that starts at an offset of the window, from the records of its chunk (the class of an
    // address).  The caller has the block, so its chunk has an owner.  None for an offset where no block starts and that
    // no slab holds.  Complexity: O(1), at most two loads.
    [[nodiscard]] static ::foundation::core::Option<SizeClass>
    class_of_live_block(SlabView slabs, ::foundation::core::ByteCount offset) noexcept {
        auto const unit = ::foundation::core::wrapping_narrow<std::uint32_t>(offset.raw() >> kUnitShift);
        ::foundation::core::Option<SizeClass> const first =
            slabs.at(SlabBuilt{unit - unit % kUnitsPerChunk})->shared_size_class();
        if (first.is_some_and([](SizeClass found) noexcept { return slab_kind_of(found) == SlabKind::medium; }))
            return first;
        return slabs.at(SlabBuilt{unit})->shared_size_class();
    }

private:
    friend class detail::DirtyChunkDoor;

    // The record of a chunk at rest (foundation/alloc/Purge.h), for the thread that
    // has the chunk.  A release has it from its owner, and a take has it from a stack.
    // The purge has it from an acquire read of a dirty entry, which only a release of
    // an owned chunk writes.  Each owned chunk has a built record.
    [[nodiscard]] static constexpr ChunkBuilt chunk_at_rest_(ChunkIndex chunk) noexcept {
        return ChunkBuilt{chunk.raw()};
    }
};

constexpr auto detail::DirtyChunkDoor::record_at_rest_(ChunkIndex chunk) noexcept {
    return ChunkVoucher::chunk_at_rest_(chunk);
}

// ── The slot of an offset ──────────────────────────────────────────────
//
// Slot of an offset
//   The flush of a bin finds the slot of each address that it gives back: the
//   offset of the address from the first byte of its slab, over the bytes of
//   the slot of the class.  A slot is not a power of two above 128 bytes, so
//   each class holds two facts in place of a division (Granlund and
//   Montgomery, "Division by invariant integers using multiplication", 1994).
//   Write the slot of d bytes as d = m * 2^s with m odd.  The inverse of the
//   class is the word i with i * m = 1 modulo 2^64, and its shift is s.  The
//   quotient of an offset n is the product n * i modulo 2^64, turned right by s
//   bits.
//
//   For n = k * d below 2^64 the product is k * 2^s, so the quotient is k.  A
//   product with an odd word maps the words of 64 bits one to one, and so does a
//   turn.  Thus no other word n has the quotient k.  So a quotient below the
//   slots of the slab proves that n is the first byte of the slot of that
//   index.  An address inside a slot, after the last slot, before the slab or
//   with a tag byte has a quotient at or above the slots.  One compare thus
//   finds each of them.  The check file of this header holds the facts of this
//   proof for each class.

// The index of a slot in a slab: below the 4096 slots of the smallest class.
using SlabSlotIndex = ::foundation::core::Index<kSlabBitmapWords * 64>;

namespace detail {

// The facts of the slot of one class (the slot of an offset): the inverse of
// the odd part of its bytes, its bytes, the slots of its slab, and the power of
// two in its bytes.
struct SlotFacts final {
    std::uint64_t inverse = 0;
    std::uint32_t slot_bytes = 0;
    std::uint16_t slab_slots = 0;
    std::uint16_t shift = 0;
};

// The word whose product with an odd word is 1 modulo 2^64.  Each step of
// Newton doubles the low bits that are right, and the start has three of them.
// Complexity: O(1), five steps.
[[nodiscard]] consteval std::uint64_t inverse_of_odd_(std::uint64_t odd) noexcept {
    std::uint64_t inverse = odd;
    for (int step = 0; step < 5; ++step) {
        inverse *= 2 - odd * inverse;
    }
    return inverse;
}

// The facts of the classes 1 to 64, at the index of the class.  Index 0 names
// no class, and its facts hold zero.
struct SlotFactTable final {
    SlotFacts rows[kSizeClassCount + 1]{};
};

[[nodiscard]] consteval SlotFactTable build_slot_facts_() noexcept {
    SlotFactTable table{};
    for (SizeClassKey const key : ::foundation::core::IndexRange<kSizeClassCount>{}) {
        SizeClass const size_class = SizeClass::of_key(key);
        std::size_t const row = size_class.row().raw();
        std::uint64_t const slot = slot_bytes(size_class).raw();
        int const shift = ::foundation::core::countr_zero(slot);
        std::uint32_t const slots = slab_slots(size_class);
        table.rows[row].inverse = inverse_of_odd_(slot >> shift);
        table.rows[row].slot_bytes = static_cast<std::uint32_t>(slot);
        table.rows[row].slab_slots = ::foundation::core::narrow<std::uint16_t>(slots).expect("a slab has 4096 slots");
        table.rows[row].shift = ::foundation::core::narrow<std::uint16_t>(shift).expect("a shift is less than 64");
    }
    return table;
}

inline constexpr SlotFactTable kSlotFacts = build_slot_facts_();

// The facts of the class, at its row, as a copy of 16 bytes: a caller keeps
// them in registers.
[[nodiscard]] constexpr SlotFacts slot_facts_of(SizeClass size_class) noexcept {
    return kSlotFacts.rows[size_class.row().raw()];
}

// The facts of the class of a record, or the facts of zero at row 0 for a
// record with no class.
[[nodiscard]] constexpr SlotFacts slot_facts_of(::foundation::core::Option<SizeClass> size_class) noexcept {
    for (SizeClass const known : size_class) {
        return slot_facts_of(known);
    }
    return kSlotFacts.rows[0];
}

// The quotient of an offset and the slot of facts (the slot of an offset): the
// index of a slot of the slab when it is below facts.slab_slots, and else the
// proof that the offset is the first byte of no slot of the slab.  Each word is
// an offset, also one of an address before the slab.  The flush calls it with
// the facts of its class in registers.  Complexity: O(1), one multiply and one
// turn.
[[nodiscard]] constexpr std::uint64_t slot_quotient(SlotFacts const& facts,
                                                    ::foundation::core::ByteCount offset) noexcept {
    return ::foundation::core::rotr(::foundation::core::wrapping_mul(std::uint64_t{offset.raw()}, facts.inverse),
                                    facts.shift);
}

}  // namespace detail

// The slot whose first byte is offset bytes after the first byte of a slab of
// the class, or none for an offset that is not the first byte of a slot of
// the slab (the slot of an offset).  The type of the class proves its row.
// Complexity: O(1), one multiply, one turn and one compare, with no division.
[[nodiscard]] constexpr ::foundation::core::Option<SlabSlotIndex>
slot_at(SizeClass size_class, ::foundation::core::ByteCount offset) noexcept {
    detail::SlotFacts const facts = detail::slot_facts_of(size_class);
    std::uint64_t const quotient = detail::slot_quotient(facts, offset);
    if (quotient >= facts.slab_slots) return ::foundation::core::none;
    return SlabSlotIndex::check(quotient);
}

// The guard before the first section and after the last section of the
// region, and the step of each commit of a section (the region).
inline constexpr std::size_t kMetadataGuardBytes = std::size_t{2} << 20;
inline constexpr std::size_t kMetadataStepBytes = std::size_t{2} << 20;

// The offsets of the sections of the region of one window, and of each
// record (the region).  Each offset counts from the first byte of the
// reservation of the region, the first byte of its first guard.  A wrong
// offset would write outside the region, so each check is a fatal invariant
// that holds in each build and under each contract semantic, and the window
// door of the static library foundation holds no contract machinery.
class MetadataLayout final {
public:
    constexpr MetadataLayout(MetadataLayout const&) noexcept = default;
    constexpr MetadataLayout(MetadataLayout&&) noexcept = default;
    constexpr MetadataLayout& operator=(MetadataLayout const&) noexcept = default;
    constexpr MetadataLayout& operator=(MetadataLayout&&) noexcept = default;
    ~MetadataLayout() = default;

    // The layout of the region of a window of a given number of chunks, which is at most
    // the chunks of a window of 1 TiB.  Complexity: O(1).
    [[nodiscard]] static constexpr MetadataLayout of(::foundation::core::ElementCount chunks) noexcept {
        CRUCIBLE_FATAL_INVARIANT(chunks.raw() != 0);
        CRUCIBLE_FATAL_INVARIANT(chunks.raw() <= kMostChunks);
        std::size_t const count = chunks.raw();
        MetadataLayout layout{};
        layout.chunks_ = count;
        layout.map_offset_ = kMetadataGuardBytes;
        layout.chunk_records_offset_ = layout.map_offset_ + whole_steps_(count * sizeof(ChunkOwner));
        layout.slab_records_offset_ = layout.chunk_records_offset_ + whole_steps_(count * kChunkMetaBytes);
        layout.end_offset_ = layout.slab_records_offset_ + whole_steps_(count * kUnitsPerChunk * kSlabMetaBytes);
        return layout;
    }

    [[nodiscard]] constexpr ::foundation::core::ElementCount chunk_count() const noexcept {
        return ::foundation::core::ElementCount{chunks_};
    }

    // The bytes of the reservation of the region, with its two guards.
    [[nodiscard]] constexpr ::foundation::core::ByteCount region_bytes() const noexcept {
        return ::foundation::core::ByteCount{end_offset_ + kMetadataGuardBytes};
    }

    [[nodiscard]] constexpr ::foundation::core::ByteCount map_offset() const noexcept {
        return ::foundation::core::ByteCount{map_offset_};
    }
    [[nodiscard]] constexpr ::foundation::core::ByteCount map_bytes() const noexcept {
        return ::foundation::core::ByteCount{chunk_records_offset_ - map_offset_};
    }
    [[nodiscard]] constexpr ::foundation::core::ByteCount chunk_records_offset() const noexcept {
        return ::foundation::core::ByteCount{chunk_records_offset_};
    }
    [[nodiscard]] constexpr ::foundation::core::ByteCount chunk_records_bytes() const noexcept {
        return ::foundation::core::ByteCount{slab_records_offset_ - chunk_records_offset_};
    }
    [[nodiscard]] constexpr ::foundation::core::ByteCount slab_records_offset() const noexcept {
        return ::foundation::core::ByteCount{slab_records_offset_};
    }
    [[nodiscard]] constexpr ::foundation::core::ByteCount slab_records_bytes() const noexcept {
        return ::foundation::core::ByteCount{end_offset_ - slab_records_offset_};
    }

    // The offset of the ChunkMeta of a chunk of the window.
    [[nodiscard]] constexpr ::foundation::core::ByteCount chunk_meta_offset(ChunkIndex chunk) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(chunk.raw() < chunks_);
        return ::foundation::core::ByteCount{chunk_records_offset_ + std::size_t{chunk.raw()} * kChunkMetaBytes};
    }

    // The offset of the SlabMeta of a unit of a chunk of the window.
    [[nodiscard]] constexpr ::foundation::core::ByteCount slab_meta_offset(ChunkIndex chunk,
                                                                           UnitIndex unit) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(chunk.raw() < chunks_);
        std::size_t const slab = std::size_t{chunk.raw()} * kUnitsPerChunk + unit.raw();
        return ::foundation::core::ByteCount{slab_records_offset_ + slab * kSlabMetaBytes};
    }

private:
    // The chunks of a window of 1 TiB, the first size of the ladder.
    static constexpr std::size_t kMostChunks = (std::size_t{1} << 40) >> kChunkShift;

    // The bytes rounded up to a whole count of kMetadataStepBytes.
    [[nodiscard]] static constexpr std::size_t whole_steps_(std::size_t bytes) noexcept {
        return (bytes + (kMetadataStepBytes - 1)) & ~(kMetadataStepBytes - 1);
    }

    constexpr MetadataLayout() noexcept = default;

    std::size_t chunks_ = 0;
    std::size_t map_offset_ = 0;
    std::size_t chunk_records_offset_ = 0;
    std::size_t slab_records_offset_ = 0;
    std::size_t end_offset_ = 0;
    // The assignments are user-provided, so std::bit_cast builds no layout
    // from bytes (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

}  // namespace foundation::alloc
