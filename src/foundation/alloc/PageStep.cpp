// The step over the pages of a heap of the allocator of the base (the free pages
// of foundation/alloc/FreePages.h): the census of the free pages of a slab from its
// bitmap, and the give-back of each run of pages that is free, aged and not clean.
// The decommit is a door of the window in src/foundation/alloc/Root.cpp.  This file
// holds no variable: each word is a field of a HeapState or of a record of the
// metadata region.
//
// The step runs on the thread that holds the heap, so no take and no give-back of
// the heap runs beside it.  Another thread that frees a block of the heap posts it
// to the inbox, and the block stays a taken slot until the owner drains the inbox.

#include <foundation/alloc/HeapState.h>

#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Records.h>
#include <foundation/alloc/Root.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::alloc {

namespace {

constexpr UnitIndex kFirstUnit{core::StaticIndex<0>{}};

// The lowest run of set bits of a word that is not zero.
struct BitRun final {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};

[[nodiscard]] BitRun lowest_run(std::uint64_t bits) noexcept {
    std::uint32_t const first = core::wrapping_narrow<std::uint32_t>(core::countr_zero(bits));
    // The shift fills the high bits with zero, so its complement has a set bit for
    // each run but the one of all 64 bits.
    std::uint64_t const after = ~(bits >> first);
    std::uint32_t const count = after == 0 ? 64 : core::wrapping_narrow<std::uint32_t>(core::countr_zero(after));
    return BitRun{.first = first, .count = count};
}

// The bits of a run.
[[nodiscard]] std::uint64_t bits_of(BitRun run) noexcept {
    return (~std::uint64_t{0} >> (64 - run.count)) << run.first;
}

// True when each slot from first to last of the slab is free.  Complexity: the
// words of the bitmap that hold them.
[[nodiscard]] bool are_slots_free(SlabMeta const& meta, std::uint64_t first, std::uint64_t last) noexcept {
    for (std::uint64_t word = first >> 6; word <= last >> 6; ++word) {
        std::uint64_t wanted = ~std::uint64_t{0};
        if (word == first >> 6) wanted &= ~std::uint64_t{0} << (first & 63U);
        if (word == last >> 6) wanted &= ~std::uint64_t{0} >> (63U - (last & 63U));
        auto const free = static_cast<std::uint64_t>(meta.bitmap_word(BitmapWordIndex::mask(word)));
        if ((free & wanted) != wanted) return false;
    }
    return true;
}

// The free pages of one word of the page set of a slab, from its bitmap: each
// slot that touches the page is free, or the page lies past the last slot.  The
// first byte of a page can lie inside a slot.  So the walk keeps the slot of that
// byte and its place in the slot, and it steps both by one page with one compare.
// Complexity: two divisions, and the pages of the word times the bitmap words of a
// page, at most five.
[[nodiscard]] std::uint64_t free_pages_of(SlabMeta const& meta, detail::SlotFacts const& facts, SlabKind kind,
                                          PageWordIndex word) noexcept {
    std::uint32_t const pages = kind == SlabKind::small ? kPagesPerUnit : 64;
    std::uint64_t const slot_bytes = facts.slot_bytes;
    std::uint64_t const page_bytes = std::uint64_t{1} << kPageShift;
    std::uint64_t const page_slots = page_bytes / slot_bytes;
    std::uint64_t const page_rest = page_bytes % slot_bytes;
    std::uint64_t const word_start = std::uint64_t{word.raw()} * 64 * page_bytes;
    std::uint64_t first = word_start / slot_bytes;
    std::uint64_t place = word_start % slot_bytes;
    std::uint64_t free = 0;
    for (std::uint32_t page = 0; page < pages; ++page) {
        std::uint64_t next = first + page_slots;
        std::uint64_t next_place = place + page_rest;
        if (next_place >= slot_bytes) {
            next_place -= slot_bytes;
            ++next;
        }
        // The last byte of the page is in the slot before the next page when that page
        // starts a slot, else in the slot of its first byte.
        std::uint64_t last = next_place == 0 ? next - 1 : next;
        if (last >= facts.slab_slots) last = std::uint64_t{facts.slab_slots} - 1;
        if (first > last || are_slots_free(meta, first, last)) free |= std::uint64_t{1} << page;
        first = next;
        place = next_place;
    }
    return free;
}

}  // namespace

namespace detail {

struct PageStepDoor {
    // One slice of a step from the cursor, and the cursor of the rest, or a cursor
    // with no rest when the step went over each chunk of the heap.  base is the first
    // byte of the window of the heap.  Complexity: the bound of the slice.
    [[nodiscard]] static PageCursor run_slice(HeapState& heap, AddressWord base, PageCursor from,
                                              PageSliceBound bound) noexcept {
        ClaimedHeap const claimed = heap.claimed_();
        std::uint32_t const end = core::narrow<std::uint32_t>(claimed_window_chunks_(claimed).raw())
                                      .expect("a window has at most 2^19 chunks");
        HeapId const self_id = heap_of(heap.self()).expect("a claimed heap has the entry of a heap");
        std::uint32_t area = from.area();
        for (std::uint32_t raw = from.chunk().raw(); raw < end; ++raw) {
            ChunkIndex const index{raw};
            if (bound.map_entries == 0 || bound.chunks == 0) return PageCursor{index, area};
            --bound.map_entries;
            if (!is_guard_chunk(index)) {
                AddressWord const first_byte{static_cast<std::uint64_t>(base) + (std::uint64_t{raw} << kChunkShift)};
                core::Option<OwnedChunk> owned = OwnedChunk::check(heap.chunk_map(), first_byte, base, self_id);
                if (owned.is_some()) {
                    --bound.chunks;
                    OwnedChunk const chunk = std::move(owned).expect("the test above found a chunk of the heap");
                    for (; area < kPageAreas; ++area) {
                        if (!step_area(heap, claimed, chunk, area, bound.runs)) return PageCursor{index, area};
                    }
                }
            }
            area = 0;
        }
        return PageCursor{};
    }

private:
    // One area of a chunk (the page of a step).  False when the runs of the slice
    // ran out, and then the aged set of the area stays as it was.
    [[nodiscard]] static bool step_area(HeapState& heap, ClaimedHeap const& claimed, OwnedChunk chunk,
                                        std::uint32_t area, std::uint32_t& runs_left) noexcept {
        ChunkBuilt const chunk_built = ChunkVoucher::chunk_of(chunk);
        auto const record = heap.chunk_records_.at(chunk_built);
        bool const is_large = record->role() == ChunkRole::large_runs;
        if (area == 0) {
            std::uint32_t const free = is_large ? static_cast<std::uint32_t>(record->free_units())
                                                : units_with_no_slab(heap, chunk_built, record->built_units());
            return step_units(*record, claimed, chunk, free, runs_left);
        }
        // The records of the units of a chunk of large runs hold no slab.
        if (is_large) return true;
        UnitIndex const unit = UnitIndex::check(area - 1).expect("an area past the first one names a unit");
        core::Option<SlabBuilt> built = ChunkVoucher::slab_of(heap.chunk_records_, chunk_built, unit);
        if (built.is_none()) return true;
        auto const slab = heap.slab_records_.at(std::move(built).expect("the test above found the record"));
        core::Option<SizeClass> const size_class = slab->size_class();
        for (SizeClass const known : size_class) {
            return step_slab(*slab, claimed, chunk, unit, known, runs_left);
        }
        return true;
    }

    // The units of a chunk of slabs that no slab holds.  A medium slab holds the
    // whole chunk, and it has the record of its unit 0 only.
    [[nodiscard]] static std::uint32_t units_with_no_slab(HeapState const& heap, ChunkBuilt chunk,
                                                          BuiltUnits built) noexcept {
        for (SlabBuilt const first : ChunkVoucher::slab_of(heap.chunk_records_, chunk, kFirstUnit)) {
            for (SizeClass const size_class : heap.slab_records_.at(first)->size_class()) {
                if (slab_kind_of(size_class) == SlabKind::medium) return 0;
            }
        }
        return ~static_cast<std::uint32_t>(built);
    }

    [[nodiscard]] static bool step_units(ChunkMeta& record, ClaimedHeap const& claimed, OwnedChunk chunk,
                                         std::uint32_t free, std::uint32_t& runs_left) noexcept {
        auto aged = static_cast<std::uint32_t>(record.unit_set(PageSet::aged));
        auto clean = static_cast<std::uint32_t>(record.unit_set(PageSet::clean));
        for (std::uint32_t due = free & aged & ~clean; due != 0;) {
            if (runs_left == 0) return false;
            --runs_left;
            BitRun const run = lowest_run(due);
            auto const bits = core::wrapping_narrow<std::uint32_t>(bits_of(run));
            due &= ~bits;
            FreePages const pages{chunk, ChunkPageIndex::mask(std::size_t{run.first} * kPagesPerUnit),
                                  run.count * kPagesPerUnit};
            if (return_window_pages_(claimed, pages)) {
                clean |= bits;
                record.set_unit_set(PageSet::clean, UnitBits{clean});
            } else {
                aged &= ~bits;
                record.set_unit_set(PageSet::aged, UnitBits{aged});
            }
        }
        record.set_unit_set(PageSet::aged, UnitBits{free});
        return true;
    }

    [[nodiscard]] static bool step_slab(SlabMeta& slab, ClaimedHeap const& claimed, OwnedChunk chunk, UnitIndex unit,
                                        SizeClass size_class, std::uint32_t& runs_left) noexcept {
        SlabKind const kind = slab_kind_of(size_class);
        SlotFacts const facts = slot_facts_of(size_class);
        std::size_t const words = page_words_of(kind);
        // The words that are through wait for their aged set until the whole slab
        // is, so a slice that ends here leaves each aged word as it was.
        std::uint64_t free_words[kPageSetWords]{};
        for (std::size_t raw = 0; raw < words; ++raw) {
            PageWordIndex const word = PageWordIndex::mask(raw);
            std::uint64_t const free = free_pages_of(slab, facts, kind, word);
            free_words[raw] = free;
            auto aged = static_cast<std::uint64_t>(slab.page_word(PageSet::aged, kind, word));
            auto clean = static_cast<std::uint64_t>(slab.page_word(PageSet::clean, kind, word));
            for (std::uint64_t due = free & aged & ~clean; due != 0;) {
                if (runs_left == 0) return false;
                --runs_left;
                BitRun const run = lowest_run(due);
                std::uint64_t const bits = bits_of(run);
                due &= ~bits;
                std::size_t const first = unit.raw() * kPagesPerUnit + raw * 64 + run.first;
                FreePages const pages{chunk, ChunkPageIndex::mask(first), run.count};
                if (return_window_pages_(claimed, pages)) {
                    clean |= bits;
                    slab.set_page_word(PageSet::clean, kind, word, PageBits{clean});
                } else {
                    aged &= ~bits;
                    slab.set_page_word(PageSet::aged, kind, word, PageBits{aged});
                }
            }
        }
        for (std::size_t raw = 0; raw < words; ++raw) {
            slab.set_page_word(PageSet::aged, kind, PageWordIndex::mask(raw), PageBits{free_words[raw]});
        }
        return true;
    }
};

}  // namespace detail

PageCursor HeapState::step_pages_(PageCursor from, PageSliceBound bound) noexcept {
    return detail::PageStepDoor::run_slice(*this, front_.window_base_, from, bound);
}

void HeapState::run_page_slice_() noexcept {
    std::uint32_t const epoch = alloc_root_.purge_epoch(claimed_());
    bool const is_start = !page_cursor_.has_rest() && epoch != page_epoch_;
    if (is_start) page_epoch_ = epoch;
    if (is_start || page_cursor_.has_rest()) page_cursor_ = step_pages_(page_cursor_, kPageSlice);
    // Each gap divides the next larger one, so an event of a small gap passes no turn of
    // a larger one.  The turns of a drain depend on the count of the slow paths alone,
    // also when a flip starts a step in the middle of a drain (the ticks).
    std::uint64_t const larger_gap = drain_class_ != kNoDrain ? kDrainSliceGap : kHeapTickPeriod;
    std::uint64_t const gap = page_cursor_.has_rest() ? kPageSliceGap : larger_gap;
    front_.next_event_ = core::wrapping_narrow<std::uint32_t>((front_.ticks_.word() / gap + 1) * gap);
}

}  // namespace foundation::alloc
