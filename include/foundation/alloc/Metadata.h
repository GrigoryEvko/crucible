#pragma once

// The records of the metadata region of a window: one ChunkMeta for each
// chunk, one SlabMeta for each unit, and the layout of the region (the
// region).
//
//   ChunkMeta                  the owner, the placement, the partition, the
//                              page kind, the state, the role, the unit map,
//                              the built units, the decay stamp, the source
//                              word and the mark stamp of one chunk: one
//                              cache line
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
//   run_bits, first_free_run, longest_free_run
//                              the runs of free units of a unit map (the
//                              large runs)
//   SlabMeta                   the class, the free count, the summary word,
//                              the three links of its slab heap and the
//                              bitmap of one unit: 576 bytes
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
//   pages, never written, and no class.  Each padding byte is a named member
//   that stays zero.  A record lives at its place in the region, so it does
//   not copy or move, and each reader reads a field in place.  So no copy
//   of a record moves fields of mixed widths through memory.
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
//   The unit map of its ChunkMeta has a set bit for each free unit.  The
//   SlabMeta of the first unit of a live run holds the class of the run, and
//   the record of each other unit holds the class zero.  So a release reads
//   the class at the first unit of its address, and the class zero there
//   names no live run.  The SlabMeta of the unit 0 also holds the links of
//   the chunk in a slab heap of its heap, apart from its class.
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
#include <foundation/alloc/Records.h>
#include <foundation/contracts/Pre.h>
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

// The state of a chunk.  A chunk that no heap took is clean, dirty or
// purged: never written, committed with pages on the list of its node, or
// given back to the kernel with its range still reserved.
enum class ChunkState : std::uint8_t {
    clean = 0,
    owned = 1,
    dirty = 2,
    purged = 3,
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
    CRUCIBLE_FATAL_INVARIANT(units != 0 && units <= kUnitsPerChunk - start.raw());
    std::uint32_t const run = units == kUnitsPerChunk ? ~std::uint32_t{0} : (std::uint32_t{1} << units) - 1;
    return run << start.raw();
}

// The first unit of the lowest run of units free units of the map, or none.
// Each step ands the map with itself shifted down, so a set bit after the
// steps starts a run of units free units.  Complexity: at most five steps
// that double the length, and one count of the trailing zeros.
[[nodiscard]] constexpr ::foundation::core::Option<UnitIndex> first_free_run(UnitMap map,
                                                                             std::uint32_t units) noexcept {
    CRUCIBLE_FATAL_INVARIANT(units != 0 && units <= kUnitsPerChunk);
    std::uint32_t starts = static_cast<std::uint32_t>(map);
    std::uint32_t length = 1;
    while (length < units) {
        std::uint32_t const step = length < units - length ? length : units - length;
        starts &= starts >> step;
        length += step;
    }
    if (starts == 0) return ::foundation::core::none;
    // The count of a word that is not zero lies in 0 to 31.
    return UnitIndex::check(::foundation::core::wrapping_narrow<std::size_t>(::foundation::core::countr_zero(starts)));
}

// The length of the longest run of free units of the map, 0 to 32.
// Complexity: one step for each unit of that length.
[[nodiscard]] constexpr std::uint32_t longest_free_run(UnitMap map) noexcept {
    std::uint32_t bits = static_cast<std::uint32_t>(map);
    std::uint32_t length = 0;
    while (bits != 0) {
        bits &= bits >> 1;
        ++length;
    }
    return length;
}

// The tick of the heap at the last time that the chunk became free.
enum class DecayStamp : std::uint64_t {
};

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

class ChunkMeta;
class SlabMeta;
class ChunkVoucher;

namespace detail {

// The door of the chunk source to the built units of a chunk record (the
// voucher).  Its one door is protected, and the chunk source of
// foundation/alloc/Window.h derives from it, so only the start of a slab
// sets a bit.  A class outside the base cannot name a class of detail, by
// the rule owners.
class BuiltUnitsMint {
protected:
    static constexpr void mark_built_(ChunkMeta& meta, UnitIndex unit) noexcept;
};

}  // namespace detail

// The tags of the two record tables of a window (the records).  ChunkVoucher
// is the voucher of each (the voucher).
struct ChunkRecordTag final {
    using voucher = ChunkVoucher;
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
// address of a field.
class alignas(64) ChunkMeta final {
public:
    constexpr ChunkMeta() noexcept = default;
    ChunkMeta(ChunkMeta const&) = delete("a record lives at its place in the region: read its fields in place");
    ChunkMeta& operator=(ChunkMeta const&) = delete("a record lives at its place in the region");

    [[nodiscard]] constexpr ChunkOwner owner() const noexcept { return owner_; }
    [[nodiscard]] constexpr PlacementId placement() const noexcept { return placement_; }
    [[nodiscard]] constexpr Partition partition() const noexcept { return partition_; }
    [[nodiscard]] constexpr ChunkPageKind page_kind() const noexcept { return page_kind_; }
    [[nodiscard]] constexpr ChunkState state() const noexcept { return state_; }
    [[nodiscard]] constexpr ChunkRole role() const noexcept { return role_; }
    [[nodiscard]] constexpr UnitMap free_units() const noexcept { return free_units_; }
    [[nodiscard]] constexpr BuiltUnits built_units() const noexcept { return built_units_; }
    [[nodiscard]] constexpr DecayStamp decay_stamp() const noexcept { return decay_stamp_; }
    [[nodiscard]] constexpr SourceWord source_word() const noexcept { return source_word_; }
    [[nodiscard]] constexpr MarkStamp mark_stamp() const noexcept { return mark_stamp_; }

    constexpr void set_owner(ChunkOwner owner) noexcept { owner_ = owner; }
    constexpr void set_placement(PlacementId placement) noexcept { placement_ = placement; }
    constexpr void set_partition(Partition partition) noexcept { partition_ = partition; }
    constexpr void set_page_kind(ChunkPageKind page_kind) noexcept { page_kind_ = page_kind; }
    constexpr void set_state(ChunkState state) noexcept { state_ = state; }
    constexpr void set_role(ChunkRole role) noexcept { role_ = role; }
    constexpr void set_free_units(UnitMap free_units) noexcept { free_units_ = free_units; }
    constexpr void set_decay_stamp(DecayStamp decay_stamp) noexcept { decay_stamp_ = decay_stamp; }
    constexpr void set_source_word(SourceWord source_word) noexcept { source_word_ = source_word; }
    constexpr void set_mark_stamp(MarkStamp mark_stamp) noexcept { mark_stamp_ = mark_stamp; }

    // True when each field is at its offset, so each byte of the line is a
    // named field (the records).  The check file of this header holds it.
    [[nodiscard]] static consteval bool has_named_bytes() noexcept {
        return offsetof(ChunkMeta, owner_) == 0 && offsetof(ChunkMeta, placement_) == 2
            && offsetof(ChunkMeta, partition_) == 4 && offsetof(ChunkMeta, page_kind_) == 5
            && offsetof(ChunkMeta, state_) == 6 && offsetof(ChunkMeta, role_) == 7
            && offsetof(ChunkMeta, free_units_) == 8 && offsetof(ChunkMeta, built_units_) == 12
            && offsetof(ChunkMeta, decay_stamp_) == 16 && offsetof(ChunkMeta, source_word_) == 24
            && offsetof(ChunkMeta, mark_stamp_) == 32 && offsetof(ChunkMeta, spare_) == 40 && sizeof(spare_) == 24;
    }

private:
    friend class detail::BuiltUnitsMint;

    ChunkOwner owner_{ChunkOwner::none};
    PlacementId placement_{0};
    Partition partition_{Partition::data};
    ChunkPageKind page_kind_{ChunkPageKind::base};
    ChunkState state_{ChunkState::clean};
    ChunkRole role_{ChunkRole::slabs};
    UnitMap free_units_{};
    BuiltUnits built_units_{};
    DecayStamp decay_stamp_{};
    SourceWord source_word_{};
    MarkStamp mark_stamp_{};
    std::uint8_t spare_[24]{};
};

constexpr void detail::BuiltUnitsMint::mark_built_(ChunkMeta& meta, UnitIndex unit) noexcept {
    meta.built_units_ = BuiltUnits{static_cast<std::uint32_t>(meta.built_units_) | (std::uint32_t{1} << unit.raw())};
}

// The count of the words of the bitmap of a slab: 4096 slots of the smallest
// class in one unit.
inline constexpr std::size_t kSlabBitmapWords = kSlabUnitBytes / kSlotStepBytes / 64;

// The index of a word of the bitmap of a slab.
using BitmapWordIndex = ::foundation::core::Index<kSlabBitmapWords>;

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

// The record of one unit (the records): a header of one cache line and a
// bitmap of 512 bytes.  A set bit is a free slot.  Bit k of the summary word
// is set when word k of the bitmap holds a free slot.  The class of a unit
// with no slab is zero, which names no class.
//
// The three links are the place of the slab in one slab heap of its owner
// (foundation/alloc/SlabHeap.h): its first child, its next sibling, and its
// last sibling or its parent.  They are named fields in the spare bytes of
// the header, so the record keeps its size and each field before them keeps
// its offset (the decision of 2026-11-21).
class alignas(64) SlabMeta final {
public:
    constexpr SlabMeta() noexcept = default;
    SlabMeta(SlabMeta const&) = delete("a record lives at its place in the region: read its fields in place");
    SlabMeta& operator=(SlabMeta const&) = delete("a record lives at its place in the region");

    [[nodiscard]] constexpr SizeClass size_class() const noexcept { return size_class_; }
    [[nodiscard]] constexpr SlabSlotCount free_count() const noexcept { return SlabSlotCount{free_count_}; }
    [[nodiscard]] constexpr SummaryBits summary() const noexcept { return summary_; }
    [[nodiscard]] constexpr SlotBits bitmap_word(BitmapWordIndex word) const noexcept { return bitmap_[word.raw()]; }
    [[nodiscard]] constexpr SlabLink heap_child() const noexcept { return heap_child_; }
    [[nodiscard]] constexpr SlabLink heap_next() const noexcept { return heap_next_; }
    [[nodiscard]] constexpr SlabLink heap_prev() const noexcept { return heap_prev_; }

    constexpr void set_size_class(SizeClass size_class) noexcept { size_class_ = size_class; }
    constexpr void set_free_count(SlabSlotCount free_count) noexcept { free_count_ = free_count.raw(); }
    constexpr void set_summary(SummaryBits summary) noexcept { summary_ = summary; }
    constexpr void set_bitmap_word(BitmapWordIndex word, SlotBits bits) noexcept { bitmap_[word.raw()] = bits; }
    constexpr void set_heap_child(SlabLink child) noexcept { heap_child_ = child; }
    constexpr void set_heap_next(SlabLink next) noexcept { heap_next_ = next; }
    constexpr void set_heap_prev(SlabLink prev) noexcept { heap_prev_ = prev; }

    // True when each field is at its offset, so each byte of the header is a
    // named field and the bitmap starts at the second line (the records).
    // The check file of this header holds it.
    [[nodiscard]] static consteval bool has_named_bytes() noexcept {
        return offsetof(SlabMeta, size_class_) == 0 && offsetof(SlabMeta, class_padding_) == 1
            && offsetof(SlabMeta, free_count_) == 2 && offsetof(SlabMeta, count_padding_) == 4
            && offsetof(SlabMeta, summary_) == 8 && offsetof(SlabMeta, heap_child_) == 16
            && offsetof(SlabMeta, heap_next_) == 20 && offsetof(SlabMeta, heap_prev_) == 24
            && offsetof(SlabMeta, spare_) == 28 && sizeof(spare_) == 36 && offsetof(SlabMeta, bitmap_) == 64;
    }

private:
    SizeClass size_class_{};
    std::uint8_t class_padding_{0};
    std::uint16_t free_count_{0};
    std::uint32_t count_padding_{0};
    SummaryBits summary_{};
    SlabLink heap_child_{};
    SlabLink heap_next_{};
    SlabLink heap_prev_{};
    std::uint8_t spare_[36]{};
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
};

// ── The slot of an offset ──────────────────────────────────────────────
//
// Slot of an offset
//   The flush of a bin finds the slot of each address that it gives back: the
//   offset of the address from the first byte of its slab, over the bytes of
//   the slot of the class.  A slot is not a power of two above 128 bytes, so
//   each class holds a reciprocal in place of a division: c = ceil(2^F / d)
//   for the slot of d bytes, with F = kSlotFractionBits = 47.  One product
//   c * n for the offset n gives the two facts of the flush (Lemire, Kaser
//   and Kurz, "Faster remainder by direct computation", 2019): its bits from
//   F up are the index of the slot, and its low F bits are below c only when
//   n is the first byte of a slot.  An offset lies below one chunk, n < 2^21,
//   and a slot holds at least 16 bytes, so c <= 2^43 and c * n < 2^64.
//   Write c * d = 2^F + e with 0 <= e < d, and n = q * d + r with 0 <= r < d.
//   Then c * n = q * 2^F + q * e + r * c, and q * e < n < 2^21.  For r = 0 the
//   low bits are q * e: zero for q = 0, and below c for q > 0, because then
//   d <= n < 2^21 and c > 2^26.  For r > 0 they are q * e + r * c, at least c.
//   They stay below 2^F: for d < 2^21, r * c <= 2^F + e - c and c > e + 2^21;
//   for d >= 2^21, q = 0, c <= 2^26 and n * c < 2^47.  So the high bits are q
//   in each case.  The check file of this header holds the bounds on c for
//   each class.  A second test refuses an index past the slots of the slab.

// The bits of the fraction of the reciprocal of a slot (the slot of an
// offset), and their mask.
inline constexpr std::uint32_t kSlotFractionBits = 47;
inline constexpr std::uint64_t kSlotFractionMask = (std::uint64_t{1} << kSlotFractionBits) - 1;

// The index of a slot in a slab: below the 4096 slots of the smallest class.
using SlabSlotIndex = ::foundation::core::Index<kSlabBitmapWords * 64>;

namespace detail {

// The facts of the slot of one class: its reciprocal, its bytes and the
// slots of its slab.
struct SlotFacts final {
    std::uint64_t reciprocal = 0;
    std::uint32_t slot_bytes = 0;
    std::uint32_t slab_slots = 0;
};

// The facts of the classes 1 to 64, at the index of the class.  Index 0 names
// no class, and its facts hold zero.
struct SlotFactTable final {
    SlotFacts rows[kSizeClassCount + 1]{};
};

[[nodiscard]] consteval SlotFactTable build_slot_facts_() noexcept {
    SlotFactTable table{};
    for (std::uint32_t value = 1; value <= kSizeClassCount; ++value) {
        SizeClass const size_class{static_cast<std::uint8_t>(value)};
        std::uint64_t const slot = slot_bytes(size_class).raw();
        table.rows[value].reciprocal = ((std::uint64_t{1} << kSlotFractionBits) + slot - 1) / slot;
        table.rows[value].slot_bytes = static_cast<std::uint32_t>(slot);
        table.rows[value].slab_slots = slab_slots(size_class);
    }
    return table;
}

inline constexpr SlotFactTable kSlotFacts = build_slot_facts_();

// The product of an offset below one chunk and the reciprocal of the slot of
// a class (the slot of an offset): the index of the slot that holds the
// offset, and the test of its first byte.  slot_product makes one.  The word
// proves nothing, so the type has no door: a word that slot_product did not
// make gives a wrong slot, and no path reads memory through it.
class SlotProduct final {
public:
    constexpr explicit SlotProduct(std::uint64_t word) noexcept : word_{word} {}

    // The index of the slot that holds the offset.
    [[nodiscard]] constexpr std::uint64_t slot() const noexcept { return word_ >> kSlotFractionBits; }

    // True when the offset is the first byte of its slot, for the facts that
    // made the product.
    [[nodiscard]] constexpr bool is_slot_start(SlotFacts const& facts) const noexcept {
        return (word_ & kSlotFractionMask) < facts.reciprocal;
    }

private:
    std::uint64_t word_ = 0;
};

// The product of offset, below one chunk, and the reciprocal of the slot of
// facts.  The flush calls it with the facts of its class in registers.
// Complexity: O(1), one multiply.
[[nodiscard]] constexpr SlotProduct slot_product(SlotFacts const& facts,
                                                 ::foundation::core::ByteCount offset) noexcept {
    return SlotProduct{offset.raw() * facts.reciprocal};
}

}  // namespace detail

// The slot whose first byte is offset bytes after the first byte of a slab of
// the class, or none for an offset that is not the first byte of a slot of
// the slab (the slot of an offset).  The flush of a bin in the static library
// foundation calls it, so the check of the class is a fatal invariant, as in
// MetadataLayout.  Complexity: O(1), one multiply and three compares, with no
// division.
[[nodiscard]] constexpr ::foundation::core::Option<SlabSlotIndex>
slot_at(SizeClass size_class, ::foundation::core::ByteCount offset) noexcept {
    CRUCIBLE_FATAL_INVARIANT(is_size_class(size_class));
    if (offset.raw() >= kSlabChunkBytes) return ::foundation::core::none;
    detail::SlotFacts const& facts = detail::kSlotFacts.rows[static_cast<std::uint8_t>(size_class)];
    detail::SlotProduct const product = detail::slot_product(facts, offset);
    if (!product.is_slot_start(facts)) return ::foundation::core::none;
    if (product.slot() >= facts.slab_slots) return ::foundation::core::none;
    return SlabSlotIndex::check(product.slot());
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
