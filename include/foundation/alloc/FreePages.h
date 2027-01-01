#pragma once

// The free pages of a heap that go back to the kernel while their chunk holds
// live blocks.
//
//   FreePages        the runs of pages that no block uses, which one slice found
//   FreeRun          one run of them, in one chunk of a heap
//   HostPage         the size of a page of the host, and the whole ones of a set
//   PageCursor       the next unit that a step over the pages of a heap looks at
//   PageSliceBound   the most work of one slice of a step
//   free_pages_of_small(slab, size_class)    the free pages of a small slab
//   MediumCensus     the free pages of a medium slab, run after run
//
// Free pages
//   A heap that freed most of its blocks can hold a live block in each chunk, so
//   no chunk goes back whole.  A step over the pages of the heap gives back each
//   page that no live block uses.  The chunk, its slabs and each address stay as
//   they are, so the same calls give blocks at the same places with a step and
//   with none.  The next take of a block on such a page reads zero bytes, and the
//   kernel gives a frame at the first touch.  A visit of the purger offers the pages of a heap
//   at rest in place of that (the visits of foundation/alloc/HeapState.h).  Then a page can also
//   keep its frame and its old bytes, so no door gives out such a page as zero bytes.
//
// Page of a step
//   A page goes back when three facts hold at the step:
//     free     each slot that touches the page is free in the bitmap of its
//              slab.  A block in a bin or in an envelope is a taken slot, so its
//              page is not free
//     aged     the page was free at the last step too, and no take touched it
//              since then
//     used     the page is not clean, so it can have a frame
//   So a page that a heap uses again between two steps stays.  The two steps can lie
//   closer than one period, because a step with a rest goes on through a flip, and the
//   next one starts soon after its end.  The page sets of
//   foundation/alloc/Metadata.h hold the last two facts.
//   A step walks a chunk by its units, in the order of the addresses.  A run of due
//   pages goes on over each slab and over each unit that no slab holds, and over the
//   clean pages between two due ones.  So a chunk with no live block is one run, and
//   not one for each slab.  A chunk whose record tells that each free page of it is
//   clean has no such run, and a step does not walk it (the page sets of
//   foundation/alloc/Metadata.h).
//   A step that ends in the middle of a chunk does not write the aged pages of the
//   unit where its next run begins, so the next slice goes on there with the facts
//   of the last step.
//   The clean set holds what the heap did, and it counts in base pages.  Where
//   the kernel gives huge pages with no advice, a clean page can have a frame in
//   two ways.  The first touch of a chunk gives a frame to each of its pages, and
//   a later join of a chunk into a huge page gives one to each page that went
//   back.  Such a page stays resident until a take uses it or its chunk goes back.
//
// Census of a slab
//   The bitmap of a slab tells which pages are free.  A page past the last slot touches
//   no slot, so it is free too.  A small slab has 16 pages and up to 4096 slots, so its
//   census goes from page to page and looks at the slots of each one.  The slots of a page are
//   the same bits of the bitmap in each slab of the class, so a table holds them.  A step takes
//   the census of each slab of a heap, so its time counts in the first slow path of a thread
//   after a flip.  A medium slab has
//   512 pages and at most 204 slots, so its census goes from one run of free slots to the
//   next one.  A run frees the pages from the first one that starts in it up to the last
//   one that ends in it.  A page that a taken slot cuts is in no run.
//
// Pages of the host
//   The bitmaps and the page sets count in pages of 4 KiB, and an aarch64 host can have pages of
//   16 KiB or of 64 KiB.  The kernel takes back only a whole page of the host.  So a step first
//   reduces each of the three sets to the pages of the host that lie in it whole.  A run then
//   starts and ends at a page of the host.  A page of the host with one live block stays, and its
//   free part does not hold the mark of its chunk.  The give of that block sets the mark.
//
// Slice
//   A slice walks its chunks first, and then it gives its runs back with one call of the
//   kernel (decommit_all of foundation/os/PageSource.h).  The thread waits for that call,
//   and its time grows with the pages.  So a slice bounds the runs and the pages of its
//   call, and the cursor keeps the place for the next one.  A slice that has no room for a
//   whole run stops before that run.  A refused run leaves the aged set, so the step goes on
//   past it, and a later step tries it again.
//
// Proof
//   Only the page step of src/foundation/alloc/PageStep.cpp makes a FreePages, from
//   the bitmap, on the thread that holds the heap or in a visit of the purger (the
//   visits of foundation/alloc/HeapState.h).  It has no copy and no move, so
//   it lives in the frame of the step, and no take runs between the read of the
//   bitmap and the decommit.  The chunk source takes it as the one proof of a
//   decommit of parts of owned chunks (return_pages of
//   foundation/alloc/Window.h).
//
// This header is in the layer F0_primitives of utils/rule-table.txt.

#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

namespace detail {

// The step over the pages of a heap, the one maker of a FreePages.
// src/foundation/alloc/PageStep.cpp defines it.
struct PageStepDoor;

}  // namespace detail

// The pages of 4 KiB that one page of the host has: 1, 4 or 16 (the pages of the host).
class HostPage final {
public:
    // The bytes are a power of two from 4 KiB up to a unit of 64 KiB, or the process ends.
    constexpr explicit HostPage(::foundation::core::ByteCount bytes) noexcept
        : pages_{::foundation::core::wrapping_narrow<std::uint32_t>(bytes.raw() >> kPageShift)} {
        CRUCIBLE_FATAL_INVARIANT(::foundation::core::has_single_bit(bytes.raw()) && pages_ != 0
                                 && pages_ <= kPagesPerUnit);
        firsts_ = ((std::uint32_t{1} << kPagesPerUnit) - 1) / ((std::uint32_t{1} << pages_) - 1);
    }

    // The pages of the host of which each page of 4 KiB is in the set of one unit.
    // Complexity: O(1), at most four turns.
    [[nodiscard]] constexpr std::uint32_t whole(std::uint32_t pages) const noexcept {
        std::uint32_t const each = (std::uint32_t{1} << pages_) - 1;
        // Bit k of starts is set when the pages from k to k + step - 1 are in the set.
        std::uint32_t starts = pages;
        for (std::uint32_t step = 1; step < pages_; step *= 2)
            starts &= starts >> step;
        return (starts & firsts_) * each;
    }

    // The pages of 4 KiB of one page of the host.
    [[nodiscard]] constexpr std::uint32_t count() const noexcept { return pages_; }

private:
    std::uint32_t pages_ = 1;
    // One bit for the first page of each page of the host in a unit.  A step reduces each set of each unit,
    // so the division is in the constructor.
    std::uint32_t firsts_ = (std::uint32_t{1} << kPagesPerUnit) - 1;
};

namespace detail {

// What a search of a slab looks for.
enum class SlotState : std::uint8_t {
    taken,
    free,
};

// The first slot of the state from slot on, or slots when there is none.  Complexity: the words of the
// bitmap up to that slot.
[[nodiscard]] constexpr std::uint64_t find_slot_(SlabMeta const& slab, SlotState state, std::uint64_t slot,
                                                 std::uint64_t slots) noexcept {
    while (slot < slots) {
        auto const free = static_cast<std::uint64_t>(slab.bitmap_word(BitmapWordIndex::mask(slot >> 6)));
        std::uint64_t const rest = (state == SlotState::free ? free : ~free) >> (slot & 63U);
        // No bit past the last slot is set, so the search finds no slot past slots.
        if (rest != 0)
            return slot + ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countr_zero(rest));
        slot = (slot | 63U) + 1;
    }
    return slots;
}

// The slots of each page of a small slab of one class.  They lie in the words of the bitmap from first to last.  low has
// their bits in the first word, and high has the ones in the last word when it is another one.  Each slot of a word
// between the two touches the page.  A page behind the last slot has no slot.
struct PageSlots final {
    std::uint64_t low[kPagesPerUnit]{};
    std::uint64_t high[kPagesPerUnit]{};
    std::uint8_t first[kPagesPerUnit]{};
    std::uint8_t last[kPagesPerUnit]{};
};

// The rows of the small classes, at the index of the class.  Index 0 names no class.
struct PageSlotsTable final {
    PageSlots rows[kLastSmallClass + 1]{};
};
[[nodiscard]] consteval PageSlotsTable build_page_slots_() noexcept {
    PageSlotsTable table{};
    for (std::size_t row = 1; row <= kLastSmallClass; ++row) {
        std::uint64_t const slot_bytes = kSlotFacts.rows[row].slot_bytes;
        std::uint64_t const last_slot = std::uint64_t{kSlotFacts.rows[row].slab_slots} - 1;
        for (std::uint64_t page = 0; page < kPagesPerUnit; ++page) {
            std::uint64_t const first = (page << kPageShift) / slot_bytes;
            std::uint64_t const last =
                ::foundation::core::min((((page + 1) << kPageShift) - 1) / slot_bytes, last_slot);
            if (first > last) continue;
            std::uint64_t const from_first = ~std::uint64_t{0} << (first & 63U);
            std::uint64_t const up_to_last = ~std::uint64_t{0} >> (63U - (last & 63U));
            bool const is_in_one = first >> 6 == last >> 6;
            PageSlots& slots = table.rows[row];
            slots.low[page] = is_in_one ? from_first & up_to_last : from_first;
            slots.high[page] = is_in_one ? 0 : up_to_last;
            // A bitmap has 64 words, so each place fits.
            slots.first[page] = ::foundation::core::wrapping_narrow<std::uint8_t>(first >> 6);
            slots.last[page] = ::foundation::core::wrapping_narrow<std::uint8_t>(last >> 6);
        }
    }
    return table;
}
inline constexpr PageSlotsTable kPageSlots = build_page_slots_();

[[nodiscard]] constexpr PageSlots const& page_slots_of_(SizeClass size_class) noexcept {
    return kPageSlots.rows[size_class.row().raw()];
}

// The bit of a page when a slot of it is taken, and zero when taken is.  It takes no compare, so a loop of it fits
// vector registers.  The highest bit of taken | -taken is set for each word but zero.  Complexity: O(1).
[[nodiscard, gnu::always_inline]] constexpr std::uint64_t mark_taken_page_(std::uint64_t taken,
                                                                           std::uint32_t page) noexcept {
    return ((taken | ::foundation::core::wrapping_sub(std::uint64_t{0}, taken)) >> 63) << page;
}

// The pages with a taken slot, for a slab whose slots have one word of the bitmap, and for one with more words.
// Complexity: O(1), and the pages of a unit times the bitmap words of a page, at most four.
[[nodiscard]] constexpr std::uint64_t taken_pages_of_word_(std::uint64_t word, PageSlots const& slots) noexcept {
    std::uint64_t taken_pages = 0;
    for (std::uint32_t page = 0; page < kPagesPerUnit; ++page)
        taken_pages |= mark_taken_page_(slots.low[page] & ~word, page);
    return taken_pages;
}
[[nodiscard, gnu::noinline]] constexpr std::uint64_t taken_pages_of_words_(SlabMeta const& slab,
                                                                           PageSlots const& slots) noexcept {
    auto const taken_of = [&slab](std::size_t word) noexcept {
        return ~static_cast<std::uint64_t>(slab.bitmap_word(BitmapWordIndex::mask(word)));
    };
    std::uint64_t taken_pages = 0;
    for (std::uint32_t page = 0; page < kPagesPerUnit; ++page) {
        std::size_t const last = slots.last[page];
        std::uint64_t taken = (slots.low[page] & taken_of(slots.first[page])) | (slots.high[page] & taken_of(last));
        // Only a class of less than 64 bytes has a word between the two.
        for (std::size_t word = std::size_t{slots.first[page]} + 1; word < last; ++word)
            taken |= taken_of(word);
        taken_pages |= mark_taken_page_(taken, page);
    }
    return taken_pages;
}

}  // namespace detail

// The free pages of a small slab of the class, from bit 0 on (the census of a slab).  A page step does this for each
// slab of a heap, so it reads the slots of the pages from a table.  The walk over more than one word is a function of
// its own.  Inside of the page step, its values would not fit the registers.  Complexity: the pages of a unit times
// the bitmap words of a page, at most four.
[[nodiscard]] constexpr std::uint32_t free_pages_of_small(SlabMeta const& slab, SizeClass size_class) noexcept {
    CRUCIBLE_FATAL_INVARIANT(slab_kind_of(size_class) == SlabKind::small);
    detail::PageSlots const& slots = detail::page_slots_of_(size_class);
    // The slots of a class with more words are shorter than a page, so its last page has a slot in the last word.
    bool const has_one_word = slots.last[kPagesPerUnit - 1] == 0;
    auto const first_word = static_cast<std::uint64_t>(slab.bitmap_word(BitmapWordIndex::mask(0)));
    std::uint64_t const taken_pages =
        has_one_word ? detail::taken_pages_of_word_(first_word, slots) : detail::taken_pages_of_words_(slab, slots);
    return ::foundation::core::wrapping_narrow<std::uint32_t>(~taken_pages) & ((std::uint32_t{1} << kPagesPerUnit) - 1);
}

// The free pages of a medium slab, which the census finds from one page on and run after run (the census
// of a slab).  So a slice that starts or stops in the middle of a chunk pays for the runs that it saw.  The
// bitmap of the slab does not change while a census of it lives.
class MediumCensus final {
public:
    // A census of no slab, which has no free page.
    constexpr MediumCensus() noexcept = default;
    // A census of a slab of the class, from the page first on.  Complexity: O(1), one division.
    constexpr MediumCensus(SizeClass size_class, ChunkPageIndex first) noexcept
        : slots_{detail::slot_facts_of(size_class).slab_slots},
          slot_bytes_{detail::slot_facts_of(size_class).slot_bytes} {
        CRUCIBLE_FATAL_INVARIANT(slab_kind_of(size_class) == SlabKind::medium);
        // The slot that holds the first byte of the page.  A page past the last slot gives a slot past it,
        // and the search from there finds no slot.
        slot_ = (std::uint64_t{first.raw()} << kPageShift) / slot_bytes_;
        is_through_ = false;
    }

    // Finds the free pages up to end, which is at most kPagesPerChunk.  Complexity: the runs of free slots
    // up to that page that no call found before, at most one for each second slot.
    constexpr void extend_to(std::uint64_t end, SlabMeta const& slab) noexcept {
        while (!has_pages_up_to(end)) {
            std::uint64_t const first = detail::find_slot_(slab, detail::SlotState::free, slot_, slots_);
            slot_ = detail::find_slot_(slab, detail::SlotState::taken, first, slots_);
            is_through_ = slot_ == slots_;
            // The last run goes up to the end of the chunk, because no slot touches a page past the last
            // slot.  When the last slot is taken, that run has no slot.
            std::uint64_t const page = (first * slot_bytes_ + (std::uint64_t{1} << kPageShift) - 1) >> kPageShift;
            pages_.add_run(page, is_through_ ? std::uint64_t{kPagesPerChunk} : page_of_(slot_));
        }
    }
    // True when the census knows each page from its first one up to end.  Each page before the taken slot
    // that ended the last run is known.
    [[nodiscard]] constexpr bool has_pages_up_to(std::uint64_t end) const noexcept {
        return is_through_ || page_of_(slot_) >= end;
    }
    // The free pages of a unit that the census found, from bit 0 on.  A page before the first one of the
    // census has no meaning.  Complexity: O(1).
    [[nodiscard]] constexpr std::uint32_t of_unit(UnitIndex unit) const noexcept { return pages_.of_unit(unit); }

private:
    // The page of the first byte of a slot.
    [[nodiscard]] constexpr std::uint64_t page_of_(std::uint64_t slot) const noexcept {
        return (slot * slot_bytes_) >> kPageShift;
    }

    std::uint64_t slots_ = 0;
    std::uint64_t slot_bytes_ = 0;
    // The slot where the search goes on: the first one of the census, or the taken one that ended a run.
    std::uint64_t slot_ = 0;
    bool is_through_ = true;
    PageWords pages_{};
};

// One run of pages of one chunk.  A run alone proves nothing: only a run in a FreePages is free.
struct FreeRun final {
    OwnedChunk chunk;
    // The first page of the run, from the first byte of the chunk.
    ChunkPageIndex first;
    // The pages of the run: at least one, and the run ends in the chunk.
    std::uint32_t count = 0;
};

// The most runs of one FreePages: the ranges that one call of the page source takes
// (kMaxDecommitRanges of foundation/os/PageSource.h).
inline constexpr std::size_t kMaxFreeRuns = 64;

// The runs of pages that no block uses, which one slice of a step found (the proof).
class[[= ::foundation::transfer::not_sendable{}]] FreePages final {
public:
    FreePages(FreePages const&) = delete("the runs of free pages hold in the frame of the step that found them");
    FreePages& operator=(FreePages const&) = delete("the runs of free pages hold in the frame of their step");
    // A user-provided destructor, so no bit_cast and no start_lifetime_as builds
    // a run with no census.
    constexpr ~FreePages() {}

    [[nodiscard]] constexpr ::foundation::core::View<FreeRun const> runs() const& noexcept { return runs_.view(); }
    void runs() const&& = delete("a View of a temporary list of runs points into an ended list");

private:
    friend struct detail::PageStepDoor;

    constexpr FreePages() noexcept = default;

    [[nodiscard]] constexpr bool is_full_() const noexcept { return runs_.size() == kMaxFreeRuns; }
    constexpr void add_(FreeRun run) noexcept {
        CRUCIBLE_FATAL_INVARIANT(run.count != 0 && run.count <= kPagesPerChunk - run.first.raw());
        static_cast<void>(runs_.append(run).expect("the step gives a full list back first"));
    }
    constexpr void clear_() noexcept { runs_.clear(); }

    ::foundation::core::FixedList<FreeRun, kMaxFreeRuns> runs_{};
    // True when the slice found a page that is free for its first step, so it is due at the next one.
    bool has_next_ = false;
};

// The next page that a step over the pages of a heap looks at (the slice): a
// chunk of the window and a page of it.  The runs before that page have their call,
// or they lie in a box that waits for one.  The zero value is no step in progress:
// it starts a step, and the last slice of a step gives it.  A step that stopped at
// the first page of the chunk 0 has a rest, and its cursor is not the zero value.
class PageCursor final {
public:
    constexpr PageCursor() noexcept = default;
    constexpr PageCursor(ChunkIndex chunk, std::uint32_t page) noexcept : place_{chunk.raw() * kPagePlaces + page + 1} {
        CRUCIBLE_FATAL_INVARIANT(page < kPagesPerChunk);
    }

    [[nodiscard]] constexpr ChunkIndex chunk() const noexcept { return ChunkIndex{place_ / kPagePlaces}; }
    [[nodiscard]] constexpr std::uint32_t page() const noexcept {
        return has_rest() ? place_ % kPagePlaces - 1 : std::uint32_t{0};
    }
    // True when a step stopped before its last page, so it has a next slice.
    [[nodiscard]] constexpr bool has_rest() const noexcept { return place_ != 0; }

private:
    // The places of one chunk, a power of two past its pages.  The page k has the
    // place k + 1.  A window of 1 TiB has 2^19 chunks, so a place fits 32 bits.
    static constexpr std::uint32_t kPagePlaces = 1024;

    std::uint32_t place_ = 0;
};

// The most work of one slice of a step (the slice): the entries of the chunk map
// that it reads, the chunks of the heap that it walks, and the runs that it gives
// back with their pages.  The pages are at least those of one chunk, so each run fits
// an empty slice.
struct PageSliceBound final {
    std::uint32_t map_entries = 0;
    std::uint32_t chunks = 0;
    std::uint32_t runs = 0;
    std::uint32_t pages = 0;
};

// The slice with no bound, for a step in one call.
inline constexpr PageSliceBound kWholePageStep{.map_entries = ~std::uint32_t{0},
                                               .chunks = ~std::uint32_t{0},
                                               .runs = ~std::uint32_t{0},
                                               .pages = ~std::uint32_t{0}};

}  // namespace foundation::alloc
