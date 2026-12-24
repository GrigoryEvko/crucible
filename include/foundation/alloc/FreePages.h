#pragma once

// The free pages of a heap that go back to the kernel while their chunk holds
// live blocks.
//
//   FreePages        one run of pages of one chunk of a heap that no block uses
//   PageCursor       the next area that a step over the pages of a heap looks at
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
//   So a page that a heap uses again within one period stays.  The page sets of
//   foundation/alloc/Metadata.h hold the last two facts.
//   The areas of a chunk are the units that no slab holds, and then each slab.
//   A step that ends in the middle of an area does not write the aged set of that
//   area, so the next slice goes on with the facts of the last step.
//   The clean set holds what the heap did, and it counts in base pages.  Where
//   the kernel gives huge pages with no advice, a clean page can have a frame in
//   two ways.  The first touch of a chunk gives a frame to each of its pages, and
//   a later join of a chunk into a huge page gives one to each page that went
//   back.  Such a page stays resident until a take uses it or its chunk goes back.
//
// Slice
//   One decommit costs some microseconds, so a running thread gives back a bounded
//   count of runs in one slice, and the cursor keeps the place for the next one.
//   A refused run leaves the aged set, so the step goes on past it, and a later
//   step tries it again.
//
// Proof
//   Only the page step of src/foundation/alloc/PageStep.cpp makes a FreePages, from
//   the bitmap, on the thread that holds the heap.  It has no copy and no move, so
//   it lives in the frame of the step, and no take runs between the read of the
//   bitmap and the decommit.  The chunk source takes it as the one proof of a
//   decommit of a part of an owned chunk (return_pages of
//   foundation/alloc/Window.h).
//
// This header is in the layer F0_primitives of utils/rule-table.txt.

#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Index.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

namespace detail {

// The step over the pages of a heap, the one maker of a FreePages.
// src/foundation/alloc/PageStep.cpp defines it.
struct PageStepDoor;

}  // namespace detail

// One run of pages of one owned chunk that no block uses (the proof).
class[[= ::foundation::transfer::not_sendable{}]] FreePages final {
public:
    FreePages(FreePages const&) = delete("a run of free pages holds in the frame of the step that found it");
    FreePages& operator=(FreePages const&) = delete("a run of free pages holds in the frame of its step");
    // A user-provided destructor, so no bit_cast and no start_lifetime_as builds
    // a run with no census.
    constexpr ~FreePages() {}

    // The chunk of the run, which a heap owned at the census.
    [[nodiscard]] constexpr ChunkIndex chunk() const noexcept { return chunk_; }
    // The first page of the run, from the first byte of the chunk.
    [[nodiscard]] constexpr ChunkPageIndex first() const noexcept { return first_; }
    // The pages of the run: at least one, and the run ends in the chunk.
    [[nodiscard]] constexpr std::uint32_t count() const noexcept { return count_; }

private:
    friend struct detail::PageStepDoor;

    constexpr FreePages(OwnedChunk chunk, ChunkPageIndex first, std::uint32_t count) noexcept
        : chunk_{chunk.chunk()}, first_{first}, count_{count} {
        CRUCIBLE_FATAL_INVARIANT(count != 0 && count <= kPagesPerChunk - first.raw());
    }

    ChunkIndex chunk_{0};
    ChunkPageIndex first_{::foundation::core::StaticIndex<0>{}};
    std::uint32_t count_ = 0;
};

// The areas of a chunk: the area 0 is the units that no slab holds, and the area
// k + 1 is the slab of the unit k (the page of a step).
inline constexpr std::uint32_t kPageAreas = kUnitsPerChunk + 1;

// The next area that a step over the pages of a heap looks at (the slice): a
// chunk of the window and an area of it.  The zero value is no step in progress:
// it starts a step, and the last slice of a step gives it.  A step that stopped at
// the first area of the chunk 0 has a rest, and its cursor is not the zero value.
class PageCursor final {
public:
    constexpr PageCursor() noexcept = default;
    constexpr PageCursor(ChunkIndex chunk, std::uint32_t area) noexcept : place_{chunk.raw() * kAreaPlaces + area + 1} {
        CRUCIBLE_FATAL_INVARIANT(area < kPageAreas);
    }

    [[nodiscard]] constexpr ChunkIndex chunk() const noexcept { return ChunkIndex{place_ / kAreaPlaces}; }
    [[nodiscard]] constexpr std::uint32_t area() const noexcept {
        return has_rest() ? place_ % kAreaPlaces - 1 : std::uint32_t{0};
    }
    // True when a step stopped before its last area, so it has a next slice.
    [[nodiscard]] constexpr bool has_rest() const noexcept { return place_ != 0; }

private:
    // The places of one chunk, a power of two past its areas.  The area k has the
    // place k + 1.  A window of 1 TiB has 2^19 chunks, so a place fits 32 bits.
    static constexpr std::uint32_t kAreaPlaces = 64;

    std::uint32_t place_ = 0;
};

// The most work of one slice of a step (the slice): the entries of the chunk map
// that it reads, the chunks of the heap that it looks at, and the runs that it
// gives back.
struct PageSliceBound final {
    std::uint32_t map_entries = 0;
    std::uint32_t chunks = 0;
    std::uint32_t runs = 0;
};

// The slice with no bound, for a step in one call.
inline constexpr PageSliceBound kWholePageStep{
    .map_entries = ~std::uint32_t{0}, .chunks = ~std::uint32_t{0}, .runs = ~std::uint32_t{0}};

}  // namespace foundation::alloc
