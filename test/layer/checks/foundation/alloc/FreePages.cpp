// The compile-time checks of foundation/alloc/FreePages.h.

#include <foundation/alloc/FreePages.h>

#include <foundation/Transfer.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/core/Index.h>
#include <foundation/reflect/NamedBytes.h>

#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// Only the page step makes a run of free pages.  The run stays in the frame of its
// step, on the thread of the heap (the proof).
static_assert(!std::is_default_constructible_v<FreePages>
              && !std::is_constructible_v<FreePages, OwnedChunk, ChunkPageIndex, std::uint32_t>);
static_assert(!std::is_copy_constructible_v<FreePages> && !std::is_move_constructible_v<FreePages>);
static_assert(!std::is_copy_assignable_v<FreePages> && !std::is_move_assignable_v<FreePages>);
static_assert(!std::is_trivially_copyable_v<FreePages> && !::foundation::transfer::Sendable<FreePages>);
static_assert(::foundation::reflect::NamedBytes<FreePages>);

// A cursor gives back its chunk and its area, also for the last chunk of a window
// of 1 TiB.  Each cursor of a place has a rest, also the one of the area 0 of the
// chunk 0, and only the zero value has none (the slice).
namespace page_cursor_check {
inline constexpr ChunkIndex kLastChunk{(std::uint32_t{1} << 19) - 1};
[[nodiscard]] consteval bool holds(ChunkIndex chunk, std::uint32_t area) {
    PageCursor const cursor{chunk, area};
    return cursor.chunk().raw() == chunk.raw() && cursor.area() == area && cursor.has_rest();
}
}  // namespace page_cursor_check
static_assert(!PageCursor{}.has_rest() && PageCursor{}.chunk().raw() == 0 && PageCursor{}.area() == 0);
static_assert(page_cursor_check::holds(ChunkIndex{0}, 0));
static_assert(page_cursor_check::holds(ChunkIndex{0}, kPageAreas - 1) && page_cursor_check::holds(ChunkIndex{7}, 0));
static_assert(page_cursor_check::holds(page_cursor_check::kLastChunk, kPageAreas - 1));
static_assert(kPageAreas == 33 && sizeof(PageCursor) == 4);

}  // namespace foundation::alloc
