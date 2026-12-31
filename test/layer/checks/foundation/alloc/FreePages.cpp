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

// The table of the slots of a page (the census of a slab).  The last page of a slab has its last slot in the word 0 only
// when the whole slab has one word.  A page of 16 bytes has four words, and the two between the first and the last are
// whole.  A page of 256 bytes has 16 slots in one word, and the page 4 starts the word 1.  The second page of the class
// of 96 bytes has the slots 42 to 85, which lie in two words.  One taken slot of a class whose slots are longer than a
// page takes each page that the slot touches.
namespace page_slots_check {
[[nodiscard]] consteval SizeClass class_of(std::size_t bytes) {
    return class_of_rounded_bytes(::foundation::core::ByteCount{bytes}).expect("the size has a class");
}
[[nodiscard]] consteval bool last_page_tells_the_words() {
    for (std::size_t row = 1; row <= kLastSmallClass; ++row) {
        bool const has_one_word = detail::kSlotFacts.rows[row].slab_slots <= 64;
        if (has_one_word != (detail::kPageSlots.rows[row].last[kPagesPerUnit - 1] == 0)) return false;
    }
    return true;
}
struct Page final {
    std::uint8_t first = 0;
    std::uint8_t last = 0;
    std::uint64_t low = 0;
    std::uint64_t high = 0;

    [[nodiscard]] friend constexpr bool operator==(Page, Page) noexcept = default;
};
[[nodiscard]] consteval Page page_of(std::size_t bytes, std::size_t page) {
    detail::PageSlots const& slots = detail::page_slots_of_(class_of(bytes));
    return Page{.first = slots.first[page], .last = slots.last[page], .low = slots.low[page], .high = slots.high[page]};
}
[[nodiscard]] consteval std::uint64_t taken_pages(std::size_t bytes, std::uint64_t taken) {
    return detail::taken_pages_of_word_(~taken, detail::page_slots_of_(class_of(bytes)));
}
inline constexpr std::uint64_t kWholeWord = ~std::uint64_t{0};
}  // namespace page_slots_check
static_assert(page_slots_check::last_page_tells_the_words());
static_assert(page_slots_check::page_of(16, 1)
              == page_slots_check::Page{
                  .first = 4, .last = 7, .low = page_slots_check::kWholeWord, .high = page_slots_check::kWholeWord});
static_assert(page_slots_check::page_of(64, 15)
              == page_slots_check::Page{.first = 15, .last = 15, .low = page_slots_check::kWholeWord});
static_assert(page_slots_check::page_of(256, 4) == page_slots_check::Page{.first = 1, .last = 1, .low = 0xFFFF});
static_assert(page_slots_check::page_of(96, 1)
              == page_slots_check::Page{
                  .last = 1, .low = page_slots_check::kWholeWord << 42, .high = (std::uint64_t{1} << 22) - 1});
static_assert(page_slots_check::taken_pages(1024, 0) == 0 && page_slots_check::taken_pages(1024, ~0ULL) == 0xFFFF);
static_assert(page_slots_check::taken_pages(1024, 0x10) == 0x2 && page_slots_check::taken_pages(4096, 2) == 0x2);
static_assert(page_slots_check::taken_pages(8192, 2) == 0xC && page_slots_check::taken_pages(6144, 1) == 0x3);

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
