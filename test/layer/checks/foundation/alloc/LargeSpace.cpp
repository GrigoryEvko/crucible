// The compile-time checks of foundation/alloc/LargeSpace.h.

#include <foundation/alloc/LargeSpace.h>

#include <cstddef>
#include <type_traits>

namespace foundation::alloc {

// The blocks of a space have one set of lists and one turn, at one place.
static_assert(!std::is_copy_constructible_v<LargeSpace> && !std::is_move_constructible_v<LargeSpace>);
static_assert(!std::is_copy_constructible_v<SpaceTurn> && !std::is_move_constructible_v<SpaceTurn>);
static_assert(std::is_trivially_destructible_v<LargeSpace> && std::is_trivially_destructible_v<RunRecord>);

// Two records share a cache line, and so do two words, at a middle of a table that is a multiple of 64.
static_assert(sizeof(RunRecord) == 32 && alignof(RunRecord) <= 32);
static_assert(sizeof(GranuleWord) == 32 && alignof(GranuleWord) <= 32);

// The table reads zero before its first write, and a zeroed record has no run.
static_assert(static_cast<std::uint32_t>(RunSlot::none) == 0 && static_cast<std::uint32_t>(RunState::none) == 0);
static_assert(static_cast<std::uint32_t>(RunSlot::end) < static_cast<std::uint32_t>(RunSlot::first));

// Each block holds a granule with an entry, and each word has the entries of its granules.
static_assert(kGranulesOfWord % kFewestGranules == 0);
static_assert(GranuleWord::kEntries == kGranulesOfWord / kFewestGranules);

// The words of the turn and the stack have a line each, so a give with no turn leaves the line of the turn alone.
static_assert(sizeof(SpaceTurn) == 128 && alignof(LargeSpace) % 128 == 0);

// Each space has one page, and its place in a list is one shift.
static_assert(sizeof(LargeSpace) == 2048 && alignof(LargeSpace) == 2048);

// Only the search of a space makes a place at its end, and the take of that place refuses each other run.
static_assert(!std::is_constructible_v<TopPlace, GranuleRun> && !std::is_convertible_v<GranuleRun, TopPlace>);
static_assert(std::is_invocable_v<decltype(&LargeSpace::take_top), LargeSpace&, TopPlace>);
static_assert(!std::is_invocable_v<decltype(&LargeSpace::take_top), LargeSpace&, GranuleRun>);

// A place that no block used has one holder, and no give of a block takes it, so it gets no note.
static_assert(!std::is_constructible_v<FreePlace, GranuleRun> && !std::is_convertible_v<FreePlace, GranuleRun>);
static_assert(!std::is_copy_constructible_v<FreePlace> && std::is_trivially_move_constructible_v<FreePlace>);
static_assert(std::is_invocable_v<decltype(&LargeSpace::put_back), LargeSpace&, FreePlace>);
static_assert(!std::is_invocable_v<decltype(&LargeSpace::give), LargeSpace&, FreePlace>);
static_assert(!std::is_invocable_v<decltype(&LargeSpace::try_give), LargeSpace&, FreePlace, TurnMark>);

// Only the lookup of a space makes a live block, so no wrong run has a give with no check.
static_assert(!std::is_constructible_v<LiveBlock, RunSlot, GranuleRun> && !std::is_default_constructible_v<LiveBlock>);
static_assert(!std::is_invocable_v<decltype(&LargeSpace::give_live), LargeSpace&, GranuleRun, TurnMark>);

// A run with no granule overlaps nothing, and two runs beside each other do not overlap.
static_assert(!GranuleRun{5, 0}.overlaps(GranuleRun{6, 3}) && !GranuleRun{1, 4}.overlaps(GranuleRun{5, 2}));
static_assert(GranuleRun{1, 5}.overlaps(GranuleRun{5, 2}) && GranuleRun{5, 2}.overlaps(GranuleRun{1, 5}));

}  // namespace foundation::alloc
