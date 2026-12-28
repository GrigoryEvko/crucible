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
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::alloc {

namespace {

constexpr UnitIndex kFirstUnit{core::StaticIndex<0>{}};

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
    // byte of the window of the heap.  The runs of the walk go back in one call at its
    // end.  Complexity: the bound of the slice.
    [[nodiscard]] static PageCursor run_slice(HeapState& heap, AddressWord base, PageCursor from, PageSliceBound bound,
                                              HostPage host) noexcept {
        // A run of a whole chunk that fits no slice would stop each slice of the step.
        CRUCIBLE_FATAL_INVARIANT(bound.pages >= kPagesPerChunk);
        ClaimedHeap const claimed = heap.claimed_();
        FreePages found{};
        PageCursor const rest = walk_chunks(heap, claimed, base, from, bound, host, found);
        give_back(heap, claimed, found);
        return rest;
    }

private:
    // The walk of a slice, which puts the runs that are due into found.
    [[nodiscard]] static PageCursor walk_chunks(HeapState& heap, ClaimedHeap const& claimed, AddressWord base,
                                                PageCursor from, PageSliceBound bound, HostPage host,
                                                FreePages& found) noexcept {
        std::uint32_t const end = core::narrow<std::uint32_t>(claimed_window_chunks_(claimed).raw())
                                      .expect("a window has at most 2^19 chunks");
        HeapId const self_id = heap_of(heap.self()).expect("a claimed heap has the entry of a heap");
        std::uint32_t unit = from.unit();
        for (std::uint32_t raw = from.chunk().raw(); raw < end; ++raw) {
            ChunkIndex const index{raw};
            if (bound.map_entries == 0 || bound.chunks == 0) return PageCursor{index, unit};
            --bound.map_entries;
            if (!is_guard_chunk(index)) {
                AddressWord const first_byte{static_cast<std::uint64_t>(base) + (std::uint64_t{raw} << kChunkShift)};
                core::Option<OwnedChunk> owned = OwnedChunk::check(heap.chunk_map(), first_byte, base, self_id);
                if (owned.is_some()) {
                    OwnedChunk const chunk = std::move(owned).expect("the test above found a chunk of the heap");
                    auto const record = heap.chunk_records_.at(ChunkVoucher::chunk_of(chunk));
                    if (record->can_hold_free_frames()) {
                        --bound.chunks;
                        if (unit == 0) record->forget_free_frames();
                        unit = step_chunk(heap, claimed, chunk, unit, bound, host, found);
                        if (unit < kUnitsPerChunk) {
                            record->note_free_frames();
                            return PageCursor{index, unit};
                        }
                    }
                }
            }
            unit = 0;
        }
        return PageCursor{};
    }

    // The bits of the 16 pages of a unit.
    static constexpr std::uint32_t kUnitPages = (std::uint32_t{1} << kPagesPerUnit) - 1;

    // The free pages and the two page sets of one unit, one bit for each page.
    struct UnitPages final {
        std::uint32_t free = 0;
        std::uint32_t aged = 0;
        std::uint32_t clean = 0;
    };

    // The pages of one chunk by unit.  A unit that no slab holds has one bit for all its pages in
    // the record of the chunk.  A small slab holds one unit.  A medium slab holds each unit, and
    // it has the record of the unit 0 only.
    class ChunkPages final {
    public:
        ChunkPages(HeapState& heap, OwnedChunk chunk) noexcept
            : heap_{heap}, built_{ChunkVoucher::chunk_of(chunk)}, is_large_{has_role_(heap, built_)} {
            if (is_large_) return;
            with_slab_(kFirstUnit, [this](SlabMeta&, SizeClass size_class) noexcept {
                is_medium_ = slab_kind_of(size_class) == SlabKind::medium;
            });
        }

        // Complexity: the census of the pages of a small slab, or of one word of a medium one for
        // each fourth unit.
        [[nodiscard]] UnitPages read(UnitIndex unit) noexcept {
            UnitPages pages{};
            if (has_no_slab_(unit)) {
                auto const record = heap_.chunk_records_.at(built_);
                std::uint32_t const bit = std::uint32_t{1} << unit.raw();
                std::uint32_t const free = is_large_ ? static_cast<std::uint32_t>(record->free_units()) : bit;
                pages.free = (free & bit) != 0 ? kUnitPages : 0;
                pages.aged = (static_cast<std::uint32_t>(record->unit_set(PageSet::aged)) & bit) != 0 ? kUnitPages : 0;
                pages.clean =
                    (static_cast<std::uint32_t>(record->unit_set(PageSet::clean)) & bit) != 0 ? kUnitPages : 0;
                return pages;
            }
            with_slab_(slab_unit_(unit), [this, unit, &pages](SlabMeta& slab, SizeClass size_class) noexcept {
                Place const place = place_of_(unit);
                if (place.shift == 0 || !has_free_word_) {
                    free_word_ = free_pages_of(slab, slot_facts_of(size_class), kind_(), place.word);
                    has_free_word_ = true;
                }
                pages.free = pages_at_(free_word_, place);
                pages.aged = pages_at_(slab.page_word(PageSet::aged, kind_(), place.word), place);
                pages.clean = pages_at_(slab.page_word(PageSet::clean, kind_(), place.word), place);
            });
            return pages;
        }

        // Writes the pages of replaced in a set of the unit: the ones of pages are then in the set, and the
        // others are not.  A unit with no slab has one bit, and its pages are all in the set or none.
        void write(PageSet set, UnitIndex unit, std::uint32_t replaced, std::uint32_t pages) noexcept {
            if (has_no_slab_(unit)) {
                auto const record = heap_.chunk_records_.at(built_);
                std::uint32_t const bit = std::uint32_t{1} << unit.raw();
                auto const units = static_cast<std::uint32_t>(record->unit_set(set));
                record->set_unit_set(set, UnitBits{pages != 0 ? units | bit : units & ~bit});
                return;
            }
            with_slab_(slab_unit_(unit), [this, set, unit, replaced, pages](SlabMeta& slab, SizeClass) noexcept {
                Place const place = place_of_(unit);
                auto const word = static_cast<std::uint64_t>(slab.page_word(set, kind_(), place.word));
                std::uint64_t const kept = word & ~(std::uint64_t{replaced} << place.shift);
                slab.set_page_word(set, kind_(), place.word, PageBits{kept | std::uint64_t{pages} << place.shift});
            });
        }

        // The step leaves a page of the chunk that is free and not clean (the page sets of
        // foundation/alloc/Metadata.h).
        void note_free_frames() noexcept { heap_.chunk_records_.at(built_)->note_free_frames(); }

    private:
        // The place of the pages of a unit in the page words of its slab.
        struct Place final {
            PageWordIndex word;
            std::uint32_t shift = 0;
        };

        [[nodiscard]] static bool has_role_(HeapState const& heap, ChunkBuilt built) noexcept {
            return heap.chunk_records_.at(built)->role() == ChunkRole::large_runs;
        }
        [[nodiscard]] SlabKind kind_() const noexcept { return is_medium_ ? SlabKind::medium : SlabKind::small; }
        [[nodiscard]] UnitIndex slab_unit_(UnitIndex unit) const noexcept { return is_medium_ ? kFirstUnit : unit; }
        // The records of the units of a chunk of large runs hold no slab.
        [[nodiscard]] bool has_no_slab_(UnitIndex unit) const noexcept {
            return is_large_ || ChunkVoucher::slab_of(heap_.chunk_records_, built_, slab_unit_(unit)).is_none();
        }
        [[nodiscard]] Place place_of_(UnitIndex unit) const noexcept {
            constexpr std::size_t kUnitsPerWord = 64 / kPagesPerUnit;
            if (!is_medium_) return Place{.word = PageWordIndex::mask(0)};
            auto const rank = core::wrapping_narrow<std::uint32_t>(unit.raw() % kUnitsPerWord);
            return Place{.word = PageWordIndex::mask(unit.raw() / kUnitsPerWord), .shift = rank * kPagesPerUnit};
        }
        [[nodiscard]] static std::uint32_t pages_at_(std::uint64_t word, Place place) noexcept {
            return core::wrapping_narrow<std::uint32_t>(word >> place.shift) & kUnitPages;
        }
        [[nodiscard]] static std::uint32_t pages_at_(PageBits word, Place place) noexcept {
            return pages_at_(static_cast<std::uint64_t>(word), place);
        }

        // Runs body with the record of the slab of the unit and its class.  A record with no class
        // has no page to give, and body does not run.
        template <class Body>
        void with_slab_(UnitIndex unit, Body const& body) const noexcept {
            for (SlabBuilt const slab : ChunkVoucher::slab_of(heap_.chunk_records_, built_, unit)) {
                auto const record = heap_.slab_records_.at(slab);
                for (SizeClass const size_class : record->size_class())
                    body(*record, size_class);
            }
        }

        HeapState& heap_;
        ChunkBuilt built_;
        bool is_large_ = false;
        bool is_medium_ = false;
        // The free pages of the last word of a medium slab.
        bool has_free_word_ = false;
        std::uint64_t free_word_ = 0;
    };

    // The pages of a run, from the first byte of its chunk.  An empty run has no page.
    struct PageRun final {
        std::uint32_t first = 0;
        std::uint32_t end = 0;

        [[nodiscard]] bool is_empty() const noexcept { return end == 0; }
        // The pages of the run in a unit.
        [[nodiscard]] std::uint32_t pages_in(std::uint32_t unit) const noexcept {
            std::uint32_t const start = unit * kPagesPerUnit;
            std::uint32_t const low = first > start ? first - start : 0;
            std::uint32_t const high = end < start + kPagesPerUnit ? end - start : kPagesPerUnit;
            return ((std::uint32_t{1} << high) - 1) & ~((std::uint32_t{1} << low) - 1);
        }
    };

    [[nodiscard]] static UnitIndex unit_at(std::uint32_t unit) noexcept {
        return UnitIndex::check(unit).expect("a unit below the units of a chunk");
    }

    // Gives the runs back in one call, and ends the list.  The pages of a run are then clean, or
    // they leave the aged set when the kernel refused, so the step goes on past them.
    static void give_back(HeapState& heap, ClaimedHeap const& claimed, FreePages& found) noexcept {
        if (found.runs().is_empty()) return;
        os::DecommitRangeSet const refused = return_window_pages_(claimed, found);
        std::size_t rank = 0;
        for (FreeRun const& returned : found.runs()) {
            bool const is_refused = refused.test(core::Index<kMaxFreeRuns>::mask(rank));
            ++rank;
            ChunkPages pages{heap, returned.chunk};
            if (is_refused) pages.note_free_frames();
            auto const first = core::wrapping_narrow<std::uint32_t>(returned.first.raw());
            PageRun const run{.first = first, .end = first + returned.count};
            for (std::uint32_t unit = run.first / kPagesPerUnit; unit * kPagesPerUnit < run.end; ++unit) {
                std::uint32_t const of_unit = run.pages_in(unit);
                pages.write(is_refused ? PageSet::aged : PageSet::clean, unit_at(unit), of_unit,
                            is_refused ? 0 : of_unit);
            }
        }
        found.clear_();
    }

    // The units of a chunk from the cursor on, in the order of the addresses.  A run begins and ends
    // with a page that is due, and it goes on over each slab and over the pages that are clean
    // already.  The result is the unit where the next slice goes on, or kUnitsPerChunk.  When the
    // slice has no room for a run, the aged pages of that unit and of each later one stay as they
    // were.  left is the rest of the bound of the slice.  Complexity: the census of the units.
    [[nodiscard]] static std::uint32_t step_chunk(HeapState& heap, ClaimedHeap const& claimed, OwnedChunk chunk,
                                                  std::uint32_t from, PageSliceBound& left, HostPage host,
                                                  FreePages& found) noexcept {
        ChunkPages pages{heap, chunk};
        std::uint32_t free[kUnitsPerChunk]{};
        std::uint32_t settled = from;
        PageRun run{};
        // The free pages of a unit are the aged ones of the next step, when no run of the unit waits.
        auto const settle_below = [&pages, &free, &settled](std::uint32_t unit) noexcept {
            for (; settled < unit; ++settled)
                pages.write(PageSet::aged, unit_at(settled), kUnitPages, free[settled]);
        };
        // False when the slice has no room for the run.  The next slice then begins with this run.
        auto const end_run = [&heap, &claimed, chunk, &run, &left, &found, &settle_below]() noexcept {
            if (run.is_empty()) return true;
            std::uint32_t const count = run.end - run.first;
            if (left.runs == 0 || left.pages < count) {
                settle_below(run.first / kPagesPerUnit);
                return false;
            }
            --left.runs;
            left.pages -= count;
            // Only a step of a test has more runs than one call takes.
            if (found.is_full_()) give_back(heap, claimed, found);
            found.add_(FreeRun{.chunk = chunk, .first = ChunkPageIndex::mask(run.first), .count = count});
            run = PageRun{};
            return true;
        };
        for (std::uint32_t unit = from; unit < kUnitsPerChunk; ++unit) {
            UnitPages const of_unit = pages.read(unit_at(unit));
            // The kernel takes only whole pages of the host.
            UnitPages const sets{
                .free = host.whole(of_unit.free), .aged = host.whole(of_unit.aged), .clean = host.whole(of_unit.clean)};
            free[unit] = sets.free;
            // A page that is free for its first step is due at the next one.
            if ((sets.free & ~sets.aged & ~sets.clean) != 0) pages.note_free_frames();
            std::uint32_t const due = sets.free & sets.aged & ~sets.clean;
            std::uint32_t const bridge = sets.free & sets.clean;
            // Each turn takes the pages from page on that are alike.
            for (std::uint32_t page = 0; page < kPagesPerUnit;) {
                std::uint32_t const at = unit * kPagesPerUnit + page;
                if (((due >> page) & 1U) != 0) {
                    page += core::wrapping_narrow<std::uint32_t>(core::countr_one(due >> page));
                    run = PageRun{.first = run.is_empty() ? at : run.first, .end = unit * kPagesPerUnit + page};
                } else if (((bridge >> page) & 1U) != 0) {
                    page += core::wrapping_narrow<std::uint32_t>(core::countr_one(bridge >> page));
                } else {
                    if (!end_run()) return run.first / kPagesPerUnit;
                    std::uint32_t const others = (due | bridge) >> page | std::uint32_t{1} << (kPagesPerUnit - page);
                    page += core::wrapping_narrow<std::uint32_t>(core::countr_zero(others));
                }
            }
            settle_below(run.is_empty() ? unit + 1 : run.first / kPagesPerUnit);
        }
        if (!end_run()) return run.first / kPagesPerUnit;
        settle_below(kUnitsPerChunk);
        return kUnitsPerChunk;
    }
};

}  // namespace detail

PageCursor HeapState::step_pages_(PageCursor from, PageSliceBound bound, HostPage host) noexcept {
    return detail::PageStepDoor::run_slice(*this, front_.window_base_, from, bound, host);
}

void HeapState::run_page_slice_(HeapPace pace) noexcept {
    std::uint32_t const epoch = alloc_root_.purge_epoch(claimed_());
    bool const is_start = !page_cursor_.has_rest() && epoch != page_epoch_;
    if (is_start) page_epoch_ = epoch;
    if (is_start || page_cursor_.has_rest()) {
        bool const has_call = os::has_call_for_ranges();
        PageSliceBound const& of_slow = has_call ? kPageSlice : kSplitPageSlice;
        PageSliceBound const& of_busy = has_call ? kBusyPageSlice : kSingleRunSlice;
        PageSliceBound const& bound = pace == HeapPace::busy ? of_busy : of_slow;
        page_cursor_ = step_pages_(page_cursor_, bound, HostPage{os::host_page_bytes()});
    }
    // Each gap divides the next larger one, so an event of a small gap passes no turn of
    // a larger one.  The turns of a drain depend on the count of the slow paths alone,
    // also when a flip starts a step in the middle of a drain (the ticks).
    std::uint64_t const larger_gap = drain_class_ != kNoDrain ? kDrainSliceGap : kHeapTickPeriod;
    // The heap saw the flip of a different epoch already, so no look starts its step.
    bool const has_more = page_cursor_.has_rest() || page_epoch_ != epoch;
    std::uint64_t const gap = has_more ? kPageSliceGap : larger_gap;
    front_.next_event_ = core::wrapping_narrow<std::uint32_t>((front_.ticks_.word() / gap + 1) * gap);
}

}  // namespace foundation::alloc
