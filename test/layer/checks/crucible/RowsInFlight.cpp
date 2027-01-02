// The compile-time checks of crucible/RowsInFlight.h.

#include <crucible/RowsInFlight.h>

#include <crucible/IterationDetector.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace crucible::detail::rows_in_flight_checks {

struct Taker final {};
struct Giver final {};
using Rows = RowsInFlight<Taker, Giver, WorkRowLimit>;

// The log of the default budget holds the records of the ring, of the works in flight and of the
// ops that the detector holds, for ops with a usual count of records.
static_assert(WorkRowLimit::kSharedRows == 98304);
static_assert(2 * WorkRowLimit::kSharedRows + TraceRing::CAPACITY == kLogOps);
static_assert(std::uint64_t{kLogOps} * kUsualRecords == MetaLog::DEFAULT_CAPACITY);
// The longest iteration goes alone, so the rows in flight are at most the larger one of the two.
static_assert(WorkRowLimit::most_rows.raw() == IterationDetector::MAX_PERIOD);
static_assert(RegionRowLimit::most_rows.raw() == MetaLog::MAX_CAPACITY
              && RegionRowLimit::most_rows.raw() >= RegionRowLimit::kSharedRows);
// One region has at most the records of the log of the program, or four rows for each op of the longest
// iteration when that is more.
constexpr std::uint32_t kRowsOfLongest = kUsualRecords * IterationDetector::MAX_PERIOD;
static_assert(RegionRowLimit::most_rows_of_one(MetaLog::DEFAULT_BUDGET).raw()
              == ::fixy::max(MetaLog::DEFAULT_CAPACITY, kRowsOfLongest));
static_assert(RegionRowLimit::most_rows_of_one(::fixy::ByteCount{std::size_t{1}}).raw() == kRowsOfLongest);
static_assert(RegionRowLimit::most_rows_of_one(::fixy::ByteCount{std::size_t{1} << 40}) == RegionRowLimit::most_rows);

// The regions that wait hold the records of one log, or four records for each op when that is more.
// A region always counts, and the largest one does not pass the most rows of one.
static_assert(RegionRowLimit::kSharedRows == kLogOps * kUsualRecords);
static_assert(RegionRowLimit::rows_of(1, 0) == 4 && RegionRowLimit::rows_of(1000, 128000) == 128000);
static_assert(RegionRowLimit::rows_of(1000, 4000) == 4000 && RegionRowLimit::rows_of(1000, 3999) == 4000);
static_assert(RegionRowLimit::rows_of(IterationDetector::MAX_PERIOD, ~std::uint64_t{0}) == MetaLog::MAX_CAPACITY);
static_assert(IsRowLimit<WorkRowLimit> && IsRowLimit<RegionRowLimit> && !IsRowLimit<Taker>);

// Each count has the line of its writer, and the two stages count in one object.
static_assert(alignof(Rows) == 64 && sizeof(Rows) == 128);
static_assert(std::is_base_of_v<WorkRowLimit, Rows>);
static_assert(!std::is_copy_constructible_v<Rows> && !std::is_move_constructible_v<Rows>);
static_assert(!std::is_copy_assignable_v<Rows> && !std::is_move_assignable_v<Rows>);

// Each door takes the proof of its stage alone.
static_assert(std::is_invocable_v<decltype(&Rows::take), Rows&, Taker const&, std::uint64_t>
              && !std::is_invocable_v<decltype(&Rows::take), Rows&, Giver const&, std::uint64_t>);
static_assert(std::is_invocable_v<decltype(&Rows::give_back), Rows&, Giver const&, std::uint64_t>
              && !std::is_invocable_v<decltype(&Rows::give_back), Rows&, Taker const&, std::uint64_t>);

}  // namespace crucible::detail::rows_in_flight_checks
