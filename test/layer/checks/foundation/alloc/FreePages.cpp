// The compile-time checks of foundation/alloc/FreePages.h.

#include <foundation/alloc/FreePages.h>

#include <foundation/Transfer.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/PageSource.h>
#include <foundation/reflect/NamedBytes.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// Only the page step makes a list of runs of free pages.  The list stays in the frame of its
// step, on the thread of the heap (the proof).  One call of the page source takes a full list.
static_assert(!std::is_default_constructible_v<FreePages> && !std::is_constructible_v<FreePages, FreeRun>);
static_assert(kMaxFreeRuns == ::foundation::os::kMaxDecommitRanges);
static_assert(!std::is_copy_constructible_v<FreePages> && !std::is_move_constructible_v<FreePages>);
static_assert(!std::is_copy_assignable_v<FreePages> && !std::is_move_assignable_v<FreePages>);
static_assert(!std::is_trivially_copyable_v<FreePages> && !::foundation::transfer::Sendable<FreePages>);
static_assert(::foundation::reflect::names_each_byte<FreeRun>());

// The whole pages of the host in a set of the pages of a unit (the pages of the host).  With
// pages of 4 KiB, each set is whole.  Each other set loses the pages of a host page that lies in
// it only in part, and a run of whole ones stays.
namespace host_page_check {
[[nodiscard]] consteval std::uint32_t whole(std::size_t kibibytes, std::uint32_t pages) {
    return HostPage{::foundation::core::ByteCount{kibibytes << 10}}.whole(pages);
}
}  // namespace host_page_check
static_assert(host_page_check::whole(4, 0xA5C3) == 0xA5C3 && host_page_check::whole(4, 0) == 0);
static_assert(host_page_check::whole(16, 0xFFFF) == 0xFFFF && host_page_check::whole(16, 0xF7FE) == 0xF0F0);
static_assert(host_page_check::whole(16, 0x1FF8) == 0x0FF0 && host_page_check::whole(16, 0x3C3C) == 0);
static_assert(host_page_check::whole(64, 0xFFFF) == 0xFFFF && host_page_check::whole(64, 0xFFFE) == 0);
static_assert(host_page_check::whole(64, 0x7FFF) == 0);

// A cursor gives back its chunk and its page, also for the last chunk of a window
// of 1 TiB.  Each cursor of a place has a rest, also the one of the page 0 of the
// chunk 0, and only the zero value has none (the slice).
namespace page_cursor_check {
inline constexpr ChunkIndex kLastChunk{(std::uint32_t{1} << 19) - 1};
[[nodiscard]] consteval bool holds(ChunkIndex chunk, std::uint32_t page) {
    PageCursor const cursor{chunk, page};
    return cursor.chunk().raw() == chunk.raw() && cursor.page() == page && cursor.has_rest();
}
}  // namespace page_cursor_check
static_assert(!PageCursor{}.has_rest() && PageCursor{}.chunk().raw() == 0 && PageCursor{}.page() == 0);
static_assert(page_cursor_check::holds(ChunkIndex{0}, 0));
static_assert(page_cursor_check::holds(ChunkIndex{0}, kPagesPerChunk - 1)
              && page_cursor_check::holds(ChunkIndex{7}, 0));
static_assert(page_cursor_check::holds(page_cursor_check::kLastChunk, kPagesPerChunk - 1));
static_assert(sizeof(PageCursor) == 4);

// The slots of the class of 256 KiB fill the chunk, and each one has the pages of four units.  Each free slot
// frees its own units and no other one (the census of a slab).
namespace census_check {
[[nodiscard]] consteval bool frees_its_units(std::uint64_t free_slots) {
    SlabMeta slab{};
    slab.set_bitmap_word(BitmapWordIndex::mask(0), SlotBits{free_slots});
    MediumCensus census{SizeClass::constant<kLastMediumClass>(), ChunkPageIndex::mask(0)};
    census.extend_to(kPagesPerChunk, slab);
    for (std::size_t unit = 0; unit < kUnitsPerChunk; ++unit) {
        bool const is_free = ((free_slots >> (unit / 4)) & 1U) != 0;
        if (census.of_unit(UnitIndex::mask(unit)) != (is_free ? 0xFFFFU : 0U)) return false;
    }
    return true;
}
}  // namespace census_check
static_assert(slot_bytes(SizeClass::constant<kLastMediumClass>()).raw() == std::size_t{256} << 10);
static_assert(census_check::frees_its_units(0x00) && census_check::frees_its_units(0xFF));
static_assert(census_check::frees_its_units(0x04) && census_check::frees_its_units(0xA5));
// A census of no slab knows each page, and none is free.  A new census of a slab knows no page.
static_assert(MediumCensus{}.has_pages_up_to(kPagesPerChunk) && MediumCensus{}.of_unit(UnitIndex::mask(0)) == 0);
static_assert(!MediumCensus{SizeClass::constant<kLastMediumClass>(), ChunkPageIndex::mask(0)}.has_pages_up_to(1));

}  // namespace foundation::alloc
