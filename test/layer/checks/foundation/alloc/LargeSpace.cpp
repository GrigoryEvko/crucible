// The compile-time checks of foundation/alloc/LargeSpace.h.

#include <foundation/alloc/LargeSpace.h>

#include <cstddef>
#include <type_traits>

namespace foundation::alloc {

// The blocks of a space have one set of lists and one turn, at one place.
static_assert(!std::is_copy_constructible_v<LargeSpace> && !std::is_move_constructible_v<LargeSpace>);
static_assert(!std::is_copy_constructible_v<SpaceTurn> && !std::is_move_constructible_v<SpaceTurn>);
static_assert(std::is_trivially_destructible_v<LargeSpace> && std::is_trivially_destructible_v<GranuleRecord>);

// Four records share a cache line, and so do the bits of four words, at a middle of a table that is a multiple of 64.
static_assert(sizeof(GranuleRecord) == 16 && alignof(GranuleRecord) <= 16);
static_assert(sizeof(GranuleBits) == 16 && alignof(GranuleBits) <= 16);

// The table reads zero before its first write, and a zeroed record is a granule past the last block.
static_assert(std::is_same_v<decltype(GranuleRecord{}.count), std::uint32_t>);

// The words of the turn and the stack have a line each, so a give with no turn leaves the line of the turn alone.
static_assert(sizeof(SpaceTurn) == 128 && alignof(LargeSpace) == 128);

// Only the search of a space makes a place at its end, and the take of that place refuses each other run.
static_assert(!std::is_constructible_v<TopPlace, GranuleRun> && !std::is_convertible_v<GranuleRun, TopPlace>);
static_assert(std::is_invocable_v<decltype(&LargeSpace::take_top), LargeSpace&, TopPlace>);
static_assert(!std::is_invocable_v<decltype(&LargeSpace::take_top), LargeSpace&, GranuleRun>);

// A place that no block used has one holder, and no give of a block takes it, so it gets no note.
static_assert(!std::is_constructible_v<FreePlace, GranuleRun> && !std::is_convertible_v<FreePlace, GranuleRun>);
static_assert(!std::is_copy_constructible_v<FreePlace> && std::is_trivially_move_constructible_v<FreePlace>);
static_assert(std::is_invocable_v<decltype(&LargeSpace::put_back), LargeSpace&, FreePlace>);
static_assert(!std::is_invocable_v<decltype(&LargeSpace::give), LargeSpace&, FreePlace>);
static_assert(!std::is_invocable_v<decltype(&LargeSpace::give_whole), LargeSpace&, FreePlace, TurnMark>);

// A run with no granule overlaps nothing, and two runs beside each other do not overlap.
static_assert(!GranuleRun{5, 0}.overlaps(GranuleRun{6, 3}) && !GranuleRun{1, 4}.overlaps(GranuleRun{5, 2}));
static_assert(GranuleRun{1, 5}.overlaps(GranuleRun{5, 2}) && GranuleRun{5, 2}.overlaps(GranuleRun{1, 5}));

}  // namespace foundation::alloc
