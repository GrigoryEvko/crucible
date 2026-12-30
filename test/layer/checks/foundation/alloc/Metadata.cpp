// The compile-time checks of foundation/alloc/Metadata.h.

#include <foundation/alloc/Metadata.h>

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/RecordLease.h>
#include <foundation/alloc/Records.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>
#include <foundation/reflect/NamedBytes.h>
#include <foundation/reflect/ZeroImage.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// A ChunkMeta is one cache line, and each byte is a named member: owner,
// placement, partition, page kind, role, one spare byte, the unit map, the
// built units, the decay stamp, the source word, the mark stamp, the lease
// cell of 8 bytes, the dirty link, the aged units, the count of refused decommits,
// the count of the empty slabs, the mark of the page steps, the marks of the boxes,
// and the clean units.
static_assert(sizeof(ChunkMeta) == kChunkMetaBytes && alignof(ChunkMeta) == 64);
static_assert(::foundation::reflect::NamedBytes<ChunkMeta>);

// The back-off of the purge: the count of refusals saturates, and the wait
// doubles from one flip up to 32.
static_assert(refused_once_more(PurgeRefusals{}) == PurgeRefusals{1});
static_assert(refused_once_more(PurgeRefusals{kMostPurgeRefusals}) == PurgeRefusals{kMostPurgeRefusals});
static_assert(backoff_flips(PurgeRefusals{}) == 0 && backoff_flips(PurgeRefusals{1}) == 1);
static_assert(backoff_flips(PurgeRefusals{2}) == 2 && backoff_flips(PurgeRefusals{kMostPurgeRefusals}) == 32);

// A SlabMeta is a header of one cache line and a bitmap of 512 bytes, and
// each byte of the header is a named member: the class, its padding, the free
// count, its padding, the summary, the three links and the mark of the slab
// heap, its padding, the marks of the pages, the marks of the boxes, 24 spare bytes
// and the bitmap.
static_assert(sizeof(SlabMeta) == kSlabMetaBytes && alignof(SlabMeta) == 64);
static_assert(kSlabBitmapWords == 64);
static_assert(::foundation::reflect::NamedBytes<SlabMeta>);

// A record starts as the zero bytes of its region: zero pages hold the
// value-initialized record.
static_assert(::foundation::reflect::ZeroImage<ChunkMeta> && ::foundation::reflect::ZeroImage<SlabMeta>);

// A new record reads as the state of a chunk or a unit that no heap took, and
// a new slab is in no slab heap.
static_assert(ChunkMeta{}.owner() == ChunkOwner::none);
static_assert(ChunkMeta{}.role() == ChunkRole::slabs && ChunkMeta{}.free_units() == UnitMap{});
static_assert(ChunkMeta{}.built_units() == BuiltUnits{});
static_assert(!ChunkMeta{}.can_hold_free_frames());

// The pages of a unit and of a chunk (the page sets).  A page of the slot facts and
// a page of the sets is the same 4096 bytes.
static_assert(kPagesPerUnit == 16 && kPagesPerChunk == 512 && kPageSetWords == 8);

// The slots of each medium class fit the words before its page sets, and both sets
// fit the bitmap after them.
static_assert([] consteval {
    for (std::uint32_t value = kLastSmallClass + 1; value <= kLastMediumClass; ++value) {
        if (detail::kSlotFacts.rows[value].slab_slots > kMediumBitmapWords * 64) return false;
    }
    return kMediumBitmapWords + 2 * kPageSetWords <= kSlabBitmapWords;
}());

// A take of units removes them from both sets, and tells if each one was clean.
static_assert([] consteval {
    ChunkMeta meta{};
    meta.set_unit_set(PageSet::aged, kEachUnit);
    meta.set_unit_set(PageSet::clean, UnitBits{0x0000000FU});
    bool const is_clean = meta.take_units(0x00000003U);
    bool const is_half_clean = meta.take_units(0x00000018U);
    return is_clean && !is_half_clean && meta.unit_set(PageSet::aged) == UnitBits{0xFFFFFFE4U}
        && meta.unit_set(PageSet::clean) == UnitBits{0x00000004U};
}());

// A chunk of small slabs with no built slab is not empty, because no slab of it is
// in a slab heap.  The count of the empty slabs starts again with each life.
static_assert([] consteval {
    ChunkMeta meta{};
    bool const is_empty_unbuilt = meta.holds_only_empty_slabs();
    meta.add_empty_slab();
    meta.remove_empty_slab();
    meta.add_empty_slab();
    meta.clear_empty_slabs();
    return !is_empty_unbuilt && !meta.holds_only_empty_slabs();
}());

// A touch of pages removes them from both sets and no other page: the pages 3 to 5
// and the last page of a small slab, and the pages 60 to 130 and the last page of a
// medium one, which lie in four words.  The words of the slots stay.
namespace page_set_check {
[[nodiscard]] consteval ChunkPageIndex page(std::size_t raw) { return ChunkPageIndex::mask(raw); }
[[nodiscard]] consteval bool has_pages(SlabMeta const& meta, SlabKind kind, std::size_t word, std::uint64_t pages) {
    PageWordIndex const index = PageWordIndex::mask(word);
    return meta.page_word(PageSet::aged, kind, index) == PageBits{pages}
        && meta.page_word(PageSet::clean, kind, index) == PageBits{pages};
}
}  // namespace page_set_check
static_assert([] consteval {
    using namespace page_set_check;
    constexpr PageWordIndex kFirstWord = PageWordIndex::mask(0);
    SlabMeta meta{};
    meta.set_page_word(PageSet::aged, SlabKind::small, kFirstWord, PageBits{0xFFFFU});
    meta.set_page_word(PageSet::clean, SlabKind::small, kFirstWord, PageBits{0xFFFFU});
    meta.touch_pages(SlabKind::small, page(3), page(5));
    meta.touch_pages(SlabKind::small, page(15), page(15));
    return has_pages(meta, SlabKind::small, 0, 0x7FC7U);
}());
// One word says if a set of the slab can hold a page, for each kind.  It stays true
// for one page in one set.  The touch of the last page makes it false for a small
// slab, and the next word of a step does so for a medium one.
namespace page_set_check {
[[nodiscard]] consteval bool marks_follow_the_pages(PageSet set, SlabKind kind) {
    SlabMeta meta{};
    if (meta.has_page_marks()) return false;
    meta.set_page_word(set, kind, PageWordIndex::mask(0), PageBits{std::uint64_t{0x8001U}});
    if (!meta.has_page_marks()) return false;
    meta.touch_pages(kind, page(0), page(14));
    if (!meta.has_page_marks()) return false;
    meta.touch_pages(kind, page(15), page(15));
    if (!has_pages(meta, kind, 0, 0)) return false;
    if (kind == SlabKind::medium) meta.set_page_word(PageSet::aged, kind, PageWordIndex::mask(0), PageBits{});
    return !meta.has_page_marks();
}
}  // namespace page_set_check
static_assert(page_set_check::marks_follow_the_pages(PageSet::aged, SlabKind::small));
static_assert(page_set_check::marks_follow_the_pages(PageSet::clean, SlabKind::small));
static_assert(page_set_check::marks_follow_the_pages(PageSet::aged, SlabKind::medium));
static_assert(page_set_check::marks_follow_the_pages(PageSet::clean, SlabKind::medium));
// A slab that forgets its marks has both sets empty, for each kind.  Words that a
// medium slab held before it do not come back with the next page of a set.
namespace page_set_check {
[[nodiscard]] consteval bool forgets_each_page(SlabKind kind) {
    constexpr PageWordIndex kFirstWord = PageWordIndex::mask(0);
    SlabMeta meta{};
    meta.set_page_word(PageSet::aged, kind, kFirstWord, PageBits{std::uint64_t{0x00F0U}});
    meta.set_page_word(PageSet::clean, kind, kFirstWord, PageBits{std::uint64_t{0x00F0U}});
    meta.forget_page_marks();
    if (meta.has_page_marks() || !has_pages(meta, kind, 0, 0)) return false;
    meta.touch_pages(kind, page(0), page(0));
    if (meta.has_page_marks()) return false;
    meta.set_page_word(PageSet::aged, kind, kFirstWord, PageBits{std::uint64_t{0x0001U}});
    return meta.page_word(PageSet::aged, kind, kFirstWord) == PageBits{std::uint64_t{0x0001U}}
        && meta.page_word(PageSet::clean, kind, kFirstWord) == PageBits{};
}
}  // namespace page_set_check
static_assert(page_set_check::forgets_each_page(SlabKind::small));
static_assert(page_set_check::forgets_each_page(SlabKind::medium));
static_assert([] consteval {
    using namespace page_set_check;
    constexpr std::uint64_t kEach = ~std::uint64_t{0};
    SlabMeta meta{};
    for (std::size_t word = 0; word < kPageSetWords; ++word) {
        meta.set_page_word(PageSet::aged, SlabKind::medium, PageWordIndex::mask(word), PageBits{kEach});
        meta.set_page_word(PageSet::clean, SlabKind::medium, PageWordIndex::mask(word), PageBits{kEach});
    }
    meta.touch_pages(SlabKind::medium, page(60), page(130));
    meta.touch_pages(SlabKind::medium, page(511), page(511));
    bool has_slots = false;
    for (std::size_t word = 0; word < kMediumBitmapWords; ++word) {
        has_slots = has_slots || meta.bitmap_word(BitmapWordIndex::mask(word)) != SlotBits{};
    }
    return !has_slots && has_pages(meta, SlabKind::medium, 0, kEach >> 4) && has_pages(meta, SlabKind::medium, 1, 0)
        && has_pages(meta, SlabKind::medium, 2, kEach << 3) && has_pages(meta, SlabKind::medium, 3, kEach)
        && has_pages(meta, SlabKind::medium, 7, kEach >> 1);
}());

// The runs of a unit map (the large runs).  A run of 32 units covers each
// bit, and a run ends at the last unit of the chunk.
namespace unit_map_check {
inline constexpr UnitIndex kUnit0{core::StaticIndex<0>{}};
inline constexpr UnitIndex kUnit3{core::StaticIndex<3>{}};
inline constexpr UnitIndex kUnit27{core::StaticIndex<27>{}};
}  // namespace unit_map_check
static_assert(run_bits(unit_map_check::kUnit0, kUnitsPerChunk) == ~std::uint32_t{0});
static_assert(run_bits(unit_map_check::kUnit3, 5) == (std::uint32_t{0x1F} << 3));
static_assert(run_bits(unit_map_check::kUnit27, 5) == (std::uint32_t{0x1F} << 27));
// The lowest run that fits: the free units 0 to 3 and 8 to 15 hold a run of
// 4 at the unit 0, and a run of 5 or 8 only at the unit 8.
namespace unit_map_check {
inline constexpr FreeUnits kMixed = free_units_of(UnitMap{0x0000FF0FU});
[[nodiscard]] consteval std::size_t run_of(FreeUnits const& units, std::size_t count) {
    return units.first_run(core::ElementCount{count}).expect("a run that fits").raw();
}
}  // namespace unit_map_check
static_assert(unit_map_check::run_of(unit_map_check::kMixed, 4) == 0);
static_assert(unit_map_check::run_of(unit_map_check::kMixed, 5) == 8);
static_assert(unit_map_check::run_of(unit_map_check::kMixed, 8) == 8);
static_assert(unit_map_check::kMixed.first_run(core::ElementCount{9}).is_none());
static_assert(unit_map_check::run_of(free_units_of(kAllUnitsFree), kUnitsPerChunk) == 0);
static_assert(free_units_of(UnitMap{0x7FFFFFFFU}).first_run(core::ElementCount{kUnitsPerChunk}).is_none());
static_assert(free_units_of(UnitMap{}).first_run(core::ElementCount{1}).is_none());
static_assert(free_units_of(UnitMap{}).longest_run().raw() == 0
              && free_units_of(kAllUnitsFree).longest_run().raw() == kUnitsPerChunk);
static_assert(unit_map_check::kMixed.longest_run().raw() == 8
              && free_units_of(UnitMap{0x80000001U}).longest_run().raw() == 1);
// The step of a run is the largest power of two that divides its units.  The
// free units 5 to 14 hold 8 units and no run of 8 at a whole count of 8, a run
// of 7 at the unit 5, and a run of 6 at the unit 6.
static_assert(run_step(5) == 1 && run_step(12) == 4 && run_step(24) == 8 && run_step(kUnitsPerChunk) == 32);
namespace unit_map_check {
inline constexpr UnitMap kHole{0x00007FE0U};
[[nodiscard]] consteval std::size_t aligned_run_of(UnitMap map, std::uint32_t units) {
    return first_aligned_run(map, units).expect("an aligned run that fits").raw();
}
}  // namespace unit_map_check
static_assert(first_aligned_run(unit_map_check::kHole, 8).is_none());
static_assert(first_aligned_run(unit_map_check::kHole, 10).is_none());
static_assert(unit_map_check::aligned_run_of(unit_map_check::kHole, 7) == 5);
static_assert(unit_map_check::aligned_run_of(unit_map_check::kHole, 6) == 6);
static_assert(unit_map_check::aligned_run_of(kAllUnitsFree, kUnitsPerChunk) == 0);
static_assert(unit_map_check::aligned_run_of(UnitMap{0xFFFFFFE0U}, 24) == 8);
static_assert(first_aligned_run(UnitMap{}, 5).is_none());
static_assert(SlabMeta{}.free_count().raw() == 0 && SlabMeta{}.summary() == SummaryBits{});
static_assert(SlabMeta{}.heap_child().is_none() && SlabMeta{}.heap_next().is_none() && SlabMeta{}.heap_prev().is_none()
              && SlabMeta{}.heap_mark() == SlabHeapId::none);
static_assert(sizeof(SlabHeapId) == 1 && static_cast<std::uint8_t>(SlabHeapId::none) == 0);

// A record holds the class that set_size_class wrote, and no other class.
// A record with no class, or a record after clear_size_class, holds none.
static_assert([] consteval {
    SlabMeta meta{};
    bool const is_empty_held = meta.holds_class(SizeClass::constant<1>());
    meta.set_size_class(SizeClass::constant<9>());
    bool const is_written_held = meta.holds_class(SizeClass::constant<9>());
    bool const is_other_held = meta.holds_class(SizeClass::constant<10>());
    meta.clear_size_class();
    bool const is_cleared_held = meta.holds_class(SizeClass::constant<9>());
    return !is_empty_held && is_written_held && !is_other_held && !is_cleared_held;
}());

// Only SlabHeap writes the mark of a record.
template <class Meta>
concept WritesHeapMark = requires(Meta& meta) { meta.set_heap_mark(SlabHeapId{1}); };
static_assert(!WritesHeapMark<SlabMeta>);

// The voucher gives the Built of a chunk record only from an OwnedChunk or
// from the Built of a slab record, and the Built of a slab record only from
// the built units of its chunk record.  No class makes one from a number.  A
// view reads one record with the stride of its record.
static_assert(!std::is_constructible_v<ChunkBuilt, std::uint32_t>
              && !std::is_constructible_v<SlabBuilt, std::uint32_t>);
static_assert(!std::is_default_constructible_v<ChunkVoucher>);
static_assert(ChunkView::kStride == kChunkMetaBytes && SlabView::kStride == kSlabMetaBytes);

// The slot of an offset: the first byte of a slot gives its index, a byte
// inside a slot, the first byte past the slots of a slab, a byte before the
// slab and an offset with a tag byte give none.
static_assert(
    slot_at(SizeClass::constant<9>(), core::ByteCount{320}).value_or(SlabSlotIndex{core::StaticIndex<0>{}}).raw() == 2);
static_assert(slot_at(SizeClass::constant<9>(), core::ByteCount{321}).is_none());
static_assert(slot_at(SizeClass::constant<9>(), core::ByteCount{409 * 160}).is_none());
static_assert(slot_at(SizeClass::constant<1>(), core::ByteCount{kSlabUnitBytes - 16}).is_some());
static_assert(slot_at(SizeClass::constant<9>(), core::ByteCount{0 - std::size_t{160}}).is_none());
static_assert(slot_at(SizeClass::constant<9>(), core::ByteCount{(std::size_t{1} << 56) + 320}).is_none());
static_assert(detail::kSlotFacts.rows[1].inverse == 1 && detail::kSlotFacts.rows[1].shift == 4);
static_assert(sizeof(detail::SlotFacts) == 16);
// The facts of the proof, for each class (the slot of an offset).  The slot is
// an odd part times a power of two, and the inverse has the product 1 with the
// odd part.  So the quotient of k slots is k while k slots are below 2^64, and the
// slots of a slab are.  The product and the turn map the words one to one, so no
// other word has a quotient below the slots of the slab.
static_assert([] consteval {
    for (std::uint32_t value = 1; value <= kSizeClassCount; ++value) {
        detail::SlotFacts const facts = detail::kSlotFacts.rows[value];
        std::uint64_t const odd = std::uint64_t{facts.slot_bytes} >> facts.shift;
        if ((odd & 1U) == 0 || (odd << facts.shift) != facts.slot_bytes) return false;
        if (core::wrapping_mul(odd, facts.inverse) != 1) return false;
        if (facts.slab_slots == 0 || facts.slab_slots > ~std::uint64_t{0} / facts.slot_bytes) return false;
    }
    return true;
}());
static_assert(detail::kSlotFacts.rows[kSizeClassCount].slab_slots == 1);

// A record lives at its place in the region.
static_assert(!std::is_copy_constructible_v<ChunkMeta> && !std::is_copy_assignable_v<ChunkMeta>);
static_assert(!std::is_copy_constructible_v<SlabMeta> && !std::is_copy_assignable_v<SlabMeta>);

// The zero values of the enumerations are the state of a record that no heap
// took.
static_assert(Partition{} == Partition::data);
static_assert(ChunkPageKind{} == ChunkPageKind::base);

// A chunk record is a leased record of the chunk states, and it counts its
// lives, so a CheckedBuilt of a chunk names one life (the chunk states).  A
// life starts free and goes to owned, and only the OwnedChunk of the owner
// ends an owned life.  The free state is the word zero.
static_assert(LeasedRecord<ChunkMeta, ChunkRecordTag> && CountsLives<ChunkMeta>);
static_assert(std::is_same_v<lease_start_t<ChunkRecordTag>, ChunkFree>);
static_assert(MintsRecordLease<ChunkOwned, ChunkMeta, ChunkRecordTag>);
static_assert(is_lease_edge_v<ChunkRecordTag, ChunkOwned, ChunkFree, OwnedChunk>
              && !is_lease_edge_v<ChunkRecordTag, ChunkOwned, ChunkFree>);
static_assert(detail::state_word_v<ChunkRecordTag, ChunkFree> == 0);

// An owned chunk goes dirty only with the proof of the census, and a dirty
// chunk only ends its life: no edge leads from dirty back to owned in one
// life, and no mint starts a life in the dirty state.  The census is the one
// maker of its proof, which names its chunk.
static_assert(is_lease_edge_v<ChunkRecordTag, ChunkOwned, ChunkDirty, NoLiveSlots>
              && !is_lease_edge_v<ChunkRecordTag, ChunkOwned, ChunkDirty>);
static_assert(is_lease_edge_v<ChunkRecordTag, ChunkDirty, ChunkFree>
              && !is_lease_edge_v<ChunkRecordTag, ChunkDirty, ChunkOwned>);
static_assert(!MintsRecordLease<ChunkDirty, ChunkMeta, ChunkRecordTag>);
static_assert(!std::is_constructible_v<NoLiveSlots, ChunkIndex> && !std::is_default_constructible_v<NoLiveSlots>);
static_assert(!std::is_trivially_copyable_v<NoLiveSlots>);

// A dirty chunk goes purged only with the proof of a decommit, and a purged
// chunk only ends its life: it goes back neither to dirty nor to owned in
// one life, and no mint starts a life in the purged state.  The purge is the
// one maker of its proof, which names its chunk.
static_assert(is_lease_edge_v<ChunkRecordTag, ChunkDirty, ChunkPurged, PagesReturned>
              && !is_lease_edge_v<ChunkRecordTag, ChunkDirty, ChunkPurged>);
static_assert(is_lease_edge_v<ChunkRecordTag, ChunkPurged, ChunkFree>
              && !is_lease_edge_v<ChunkRecordTag, ChunkPurged, ChunkDirty>
              && !is_lease_edge_v<ChunkRecordTag, ChunkPurged, ChunkOwned>);
static_assert(!MintsRecordLease<ChunkPurged, ChunkMeta, ChunkRecordTag>);
static_assert(!std::is_constructible_v<PagesReturned, ChunkIndex> && !std::is_default_constructible_v<PagesReturned>);
static_assert(!std::is_trivially_copyable_v<PagesReturned>);

namespace metadata_check {

inline constexpr std::size_t kMebibyte = std::size_t{1} << 20;

// The region of a window of 4 GiB: 2048 chunks.
inline constexpr MetadataLayout kSmall = MetadataLayout::of(::foundation::core::ElementCount{2048});

// The region of a window of 1 TiB: 524,288 chunks.
inline constexpr MetadataLayout kLarge = MetadataLayout::of(::foundation::core::ElementCount{524288});

inline constexpr ChunkIndex kLastSmallChunk{2047};
inline constexpr ChunkIndex kLastLargeChunk{524287};
inline constexpr UnitIndex kLastUnit{::foundation::core::StaticIndex<kUnitsPerChunk - 1>{}};

}  // namespace metadata_check

// Each section starts at a whole step after the guard, and the region ends
// with a guard.
static_assert(metadata_check::kSmall.map_offset().raw() == 2 * metadata_check::kMebibyte);
static_assert(metadata_check::kSmall.map_bytes().raw() == 2 * metadata_check::kMebibyte);
static_assert(metadata_check::kSmall.chunk_records_offset().raw() == 4 * metadata_check::kMebibyte);
static_assert(metadata_check::kSmall.chunk_records_bytes().raw() == 2 * metadata_check::kMebibyte);
static_assert(metadata_check::kSmall.slab_records_offset().raw() == 6 * metadata_check::kMebibyte);
static_assert(metadata_check::kSmall.slab_records_bytes().raw() == 36 * metadata_check::kMebibyte);
static_assert(metadata_check::kSmall.region_bytes().raw() == 44 * metadata_check::kMebibyte);

// A window of 1 TiB: a map of 1 MiB in one step, chunk records of 32 MiB,
// and slab records of 9 GiB.
static_assert(metadata_check::kLarge.map_bytes().raw() == 2 * metadata_check::kMebibyte);
static_assert(metadata_check::kLarge.chunk_records_bytes().raw() == 32 * metadata_check::kMebibyte);
static_assert(metadata_check::kLarge.slab_records_bytes().raw() == 9216 * metadata_check::kMebibyte);
static_assert(metadata_check::kLarge.region_bytes().raw() == 9254 * metadata_check::kMebibyte);

// The records of the last chunk and of its last unit end inside their
// sections, and the last slab record ends at the last guard.
static_assert(metadata_check::kSmall.chunk_meta_offset(metadata_check::kLastSmallChunk).raw() + kChunkMetaBytes
              <= metadata_check::kSmall.slab_records_offset().raw());
static_assert(metadata_check::kSmall.slab_meta_offset(metadata_check::kLastSmallChunk, metadata_check::kLastUnit).raw()
                  + kSlabMetaBytes
              == metadata_check::kSmall.region_bytes().raw() - kMetadataGuardBytes);
static_assert(metadata_check::kLarge.slab_meta_offset(metadata_check::kLastLargeChunk, metadata_check::kLastUnit).raw()
                  + kSlabMetaBytes
              == metadata_check::kLarge.region_bytes().raw() - kMetadataGuardBytes);

}  // namespace foundation::alloc
