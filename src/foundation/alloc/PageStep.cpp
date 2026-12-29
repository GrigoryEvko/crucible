// The step over the pages of a heap of the allocator of the base (the free pages
// of foundation/alloc/FreePages.h): the walk of the chunks of the heap, and the
// give-back of each run of pages that is free, aged and not clean.  The decommit is
// a door of the window in src/foundation/alloc/Root.cpp.  This file holds no
// variable: each word is a field of a HeapState or of a record of the metadata
// region.
//
// The step runs on the thread that holds the heap, so no take and no give-back of
// the heap runs beside it.  Another thread that frees a block of the heap posts it
// to the inbox, and the block stays a taken slot until the owner drains the inbox.
// The purger writes no bitmap and no page set.  So a step can read the bitmap and
// the sets of a slab one time, and write a set one time at its end.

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
#include <foundation/core/Compare.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::alloc {

namespace {

constexpr UnitIndex kFirstUnit{core::StaticIndex<0>{}};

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

    // The same sets for the pages of a medium slab.
    struct MediumPages final {
        MediumCensus free{};
        PageWords aged{};
        PageWords clean{};
    };

    [[nodiscard]] static UnitIndex unit_at(std::uint32_t unit) noexcept {
        return UnitIndex::check(unit).expect("a unit below the units of a chunk");
    }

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

        [[nodiscard]] bool is_medium() const noexcept { return is_medium_; }

        // The two page sets of a medium slab, and a census of its free pages from the first page of a unit
        // on, which found none yet.  Complexity: the words of the sets.
        [[nodiscard]] MediumPages start_medium(UnitIndex from) const noexcept {
            CRUCIBLE_FATAL_INVARIANT(is_medium_);
            MediumPages pages{};
            with_slab_(kFirstUnit, [&pages, from](SlabMeta& slab, SizeClass size_class) noexcept {
                pages = MediumPages{.free = MediumCensus{size_class, ChunkPageIndex::mask(from.raw() * kPagesPerUnit)},
                                    .aged = slab.medium_pages(PageSet::aged),
                                    .clean = slab.medium_pages(PageSet::clean)};
            });
            return pages;
        }
        // Lets the census go on up to the last page of a unit.  Complexity: the runs of free slots up to it.
        void extend(MediumCensus& census, UnitIndex unit) const noexcept {
            std::uint64_t const end = (unit.raw() + 1) * kPagesPerUnit;
            if (census.has_pages_up_to(end)) return;
            with_slab_(kFirstUnit, [&census, end](SlabMeta& slab, SizeClass) noexcept { census.extend_to(end, slab); });
        }

        // The pages of a unit of another chunk.  Complexity: the census of the pages of a small slab.
        [[nodiscard]] UnitPages read(UnitIndex unit) const noexcept {
            CRUCIBLE_FATAL_INVARIANT(!is_medium_);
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
            with_slab_(unit, [&pages](SlabMeta& slab, SizeClass size_class) noexcept {
                auto const pages_in = [&slab](PageSet set) noexcept {
                    return core::wrapping_narrow<std::uint32_t>(
                        static_cast<std::uint64_t>(slab.page_word(set, SlabKind::small, PageWordIndex::mask(0))));
                };
                pages.free = free_pages_of_small(slab, size_class);
                pages.aged = pages_in(PageSet::aged);
                pages.clean = pages_in(PageSet::clean);
            });
            return pages;
        }

        // Writes a set for the units from first up to end.  change(unit, pages) takes the pages of the unit
        // that are in the set, and it gives the ones that are in the set after the call.  A unit with no slab
        // has one bit, so its pages are all in the set or none.  A medium slab gets each word one time.
        // Complexity: the units, and the words of the set of a medium slab.
        template <class Change>
        void write(PageSet set, std::uint32_t first, std::uint32_t end, Change const& change) noexcept {
            if (is_medium_) {
                with_slab_(kFirstUnit, [set, first, end, &change](SlabMeta& slab, SizeClass) noexcept {
                    PageWords pages = slab.medium_pages(set);
                    for (std::uint32_t unit = first; unit < end; ++unit)
                        pages.set_unit(unit_at(unit), change(unit, pages.of_unit(unit_at(unit))));
                    slab.set_medium_pages(set, pages);
                });
                return;
            }
            for (std::uint32_t unit = first; unit < end; ++unit) {
                if (has_no_slab_(unit_at(unit))) {
                    auto const record = heap_.chunk_records_.at(built_);
                    std::uint32_t const bit = std::uint32_t{1} << unit;
                    auto const units = static_cast<std::uint32_t>(record->unit_set(set));
                    bool const is_in = change(unit, (units & bit) != 0 ? kUnitPages : 0) != 0;
                    record->set_unit_set(set, UnitBits{is_in ? units | bit : units & ~bit});
                    continue;
                }
                with_slab_(unit_at(unit), [set, unit, &change](SlabMeta& slab, SizeClass) noexcept {
                    constexpr PageWordIndex kFirstWord = PageWordIndex::mask(0);
                    auto const pages = static_cast<std::uint64_t>(slab.page_word(set, SlabKind::small, kFirstWord));
                    std::uint32_t const after = change(unit, core::wrapping_narrow<std::uint32_t>(pages));
                    slab.set_page_word(set, SlabKind::small, kFirstWord, PageBits{std::uint64_t{after}});
                });
            }
        }

        // The step leaves a page of the chunk that is free and not clean (the page sets of
        // foundation/alloc/Metadata.h).
        void note_free_frames() noexcept { heap_.chunk_records_.at(built_)->note_free_frames(); }

    private:
        [[nodiscard]] static bool has_role_(HeapState const& heap, ChunkBuilt built) noexcept {
            return heap.chunk_records_.at(built)->role() == ChunkRole::large_runs;
        }
        // The records of the units of a chunk of large runs hold no slab.  A chunk of a medium slab does not ask.
        [[nodiscard]] bool has_no_slab_(UnitIndex unit) const noexcept {
            return is_large_ || ChunkVoucher::slab_of(heap_.chunk_records_, built_, unit).is_none();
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
    };

    // What a slice reads of a chunk, from the unit of its cursor on and unit after unit.  A medium slab has
    // one bitmap and two sets for all its units, so the census reads the sets one time, at the start, and it
    // goes over each run of free slots one time.  The step alone writes a set of the chunk while a census
    // lives, and only for units that the census gave before.
    class ChunkCensus final {
    public:
        ChunkCensus(ChunkPages const& pages, std::uint32_t from) noexcept : pages_{pages} {
            if (pages.is_medium()) medium_ = pages.start_medium(unit_at(from));
        }

        [[nodiscard]] UnitPages read(UnitIndex unit) noexcept {
            if (!pages_.is_medium()) return pages_.read(unit);
            pages_.extend(medium_.free, unit);
            return UnitPages{.free = medium_.free.of_unit(unit),
                             .aged = medium_.aged.of_unit(unit),
                             .clean = medium_.clean.of_unit(unit)};
        }

    private:
        ChunkPages const& pages_;
        MediumPages medium_{};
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
            std::uint32_t const end_unit = (run.end + kPagesPerUnit - 1) / kPagesPerUnit;
            pages.write(is_refused ? PageSet::aged : PageSet::clean, run.first / kPagesPerUnit, end_unit,
                        [&run, is_refused](std::uint32_t unit, std::uint32_t before) noexcept {
                            std::uint32_t const of_unit = run.pages_in(unit);
                            return is_refused ? before & ~of_unit : before | of_unit;
                        });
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
        ChunkCensus census{pages, from};
        std::uint32_t free[kUnitsPerChunk]{};
        // The units before settled have no run that waits, and the units before stored have their aged set.
        std::uint32_t settled = from;
        std::uint32_t stored = from;
        PageRun run{};
        // The free pages of a unit are the aged ones of the next step.  The step writes them when it leaves
        // the chunk, and before it reads an answer of the kernel in the middle of a chunk.  The heap runs no
        // take and no give-back until then, so nothing but such an answer writes the set too.  The unit of
        // the run that finds the list full is not settled at that answer.  Its write comes behind the
        // answer, so a refused page of it stays aged.
        auto const store_settled = [&pages, &free, &settled, &stored]() noexcept {
            pages.write(PageSet::aged, stored, settled,
                        [&free](std::uint32_t unit, std::uint32_t) noexcept { return free[unit]; });
            stored = settled;
        };
        // False when the slice has no room for the run.  The next slice then begins with this run.
        auto const end_run = [&heap, &claimed, chunk, &run, &left, &found, &settled, &store_settled]() noexcept {
            if (run.is_empty()) return true;
            std::uint32_t const count = run.end - run.first;
            if (left.runs == 0 || left.pages < count) {
                settled = core::max(settled, run.first / kPagesPerUnit);
                store_settled();
                return false;
            }
            --left.runs;
            left.pages -= count;
            // Only a step of a test has more runs than one call takes.
            if (found.is_full_()) {
                store_settled();
                give_back(heap, claimed, found);
            }
            found.add_(FreeRun{.chunk = chunk, .first = ChunkPageIndex::mask(run.first), .count = count});
            run = PageRun{};
            return true;
        };
        for (std::uint32_t unit = from; unit < kUnitsPerChunk; ++unit) {
            UnitPages const of_unit = census.read(unit_at(unit));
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
            settled = core::max(settled, run.is_empty() ? unit + 1 : run.first / kPagesPerUnit);
        }
        if (!end_run()) return run.first / kPagesPerUnit;
        settled = kUnitsPerChunk;
        store_settled();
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
    std::uint64_t const larger_gap = drain_class_ != kNoDrain ? kDrainSliceGap : kIdleBinPeriod;
    // The heap saw the flip of a different epoch already, so no look starts its step.
    bool const has_more = page_cursor_.has_rest() || page_epoch_ != epoch;
    std::uint64_t const gap = has_more ? kPageSliceGap : larger_gap;
    set_next_event_(HeapTick{(front_.ticks().word() / gap + 1) * gap});
}

}  // namespace foundation::alloc
