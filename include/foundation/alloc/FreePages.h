#pragma once

// The free pages of a heap that go back to the kernel while their chunk holds
// live blocks.
//
//   FreePages        the runs of pages that no block uses, which one slice found
//   FreeRun          one run of them, in one chunk of a heap
//   HostPage         the size of a page of the host, and the whole ones of a set
//   PageCursor       the next unit that a step over the pages of a heap looks at
//   PageSliceBound   the most work of one slice of a step
//
// Free pages
//   A heap that freed most of its blocks can hold a live block in each chunk, so
//   no chunk goes back whole.  A step over the pages of the heap gives back each
//   page that no live block uses.  The chunk, its slabs and each address stay as
//   they are, so the same calls give blocks at the same places with a step and
//   with none.  The next take of a block on such a page reads zero bytes, and the
//   kernel gives a frame at the first touch.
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
//   the bitmap, on the thread that holds the heap.  It has no copy and no move, so
//   it lives in the frame of the step, and no take runs between the read of the
//   bitmap and the decommit.  The chunk source takes it as the one proof of a
//   decommit of parts of owned chunks (return_pages of
//   foundation/alloc/Window.h).
//
// This header is in the layer F0_primitives of utils/rule-table.txt.

#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/contracts/Pre.h>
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
    }

    // The pages of the host of which each page of 4 KiB is in the set of one unit.
    // Complexity: O(1), at most four turns.
    [[nodiscard]] constexpr std::uint32_t whole(std::uint32_t pages) const noexcept {
        std::uint32_t const each = (std::uint32_t{1} << pages_) - 1;
        // Bit k of starts is set when the pages from k to k + step - 1 are in the set.
        std::uint32_t starts = pages;
        for (std::uint32_t step = 1; step < pages_; step *= 2)
            starts &= starts >> step;
        // One bit for the first page of each page of the host.
        std::uint32_t const firsts = ((std::uint32_t{1} << kPagesPerUnit) - 1) / each;
        return (starts & firsts) * each;
    }

private:
    std::uint32_t pages_ = 1;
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
};

// The next unit that a step over the pages of a heap looks at (the slice): a
// chunk of the window and a unit of it.  The zero value is no step in progress:
// it starts a step, and the last slice of a step gives it.  A step that stopped at
// the first unit of the chunk 0 has a rest, and its cursor is not the zero value.
class PageCursor final {
public:
    constexpr PageCursor() noexcept = default;
    constexpr PageCursor(ChunkIndex chunk, std::uint32_t unit) noexcept : place_{chunk.raw() * kUnitPlaces + unit + 1} {
        CRUCIBLE_FATAL_INVARIANT(unit < kUnitsPerChunk);
    }

    [[nodiscard]] constexpr ChunkIndex chunk() const noexcept { return ChunkIndex{place_ / kUnitPlaces}; }
    [[nodiscard]] constexpr std::uint32_t unit() const noexcept {
        return has_rest() ? place_ % kUnitPlaces - 1 : std::uint32_t{0};
    }
    // True when a step stopped before its last unit, so it has a next slice.
    [[nodiscard]] constexpr bool has_rest() const noexcept { return place_ != 0; }

private:
    // The places of one chunk, a power of two past its units.  The unit k has the
    // place k + 1.  A window of 1 TiB has 2^19 chunks, so a place fits 32 bits.
    static constexpr std::uint32_t kUnitPlaces = 64;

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
