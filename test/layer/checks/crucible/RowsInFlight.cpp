// The compile-time checks of crucible/RowsInFlight.h.

#include <crucible/RowsInFlight.h>

#include <crucible/IterationDetector.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>

#include <cstdint>
#include <type_traits>

namespace crucible::detail::rows_in_flight_checks {

struct Taker final {};
struct Giver final {};
using Rows = RowsInFlight<Taker, Giver>;

// The log of the default budget holds the records of the ring, of the works in flight and of the
// ops that the detector holds, for ops with a usual count of records.
static_assert(WorkRowLimit::kSharedRows == 98304);
static_assert(2 * WorkRowLimit::kSharedRows + TraceRing::CAPACITY == WorkRowLimit::kLogOps);
static_assert(std::uint64_t{WorkRowLimit::kLogOps} * WorkRowLimit::kUsualRecords == MetaLog::DEFAULT_CAPACITY);
// The longest iteration goes alone, so it is the most rows in flight.
static_assert(WorkRowLimit::most_rows.raw() == IterationDetector::MAX_PERIOD);

// Each count has the line of its writer, and the two stages count in one object.
static_assert(alignof(Rows) == 64 && sizeof(Rows) == 128);
static_assert(std::is_base_of_v<WorkRowLimit, Rows>);
static_assert(!std::is_copy_constructible_v<Rows> && !std::is_move_constructible_v<Rows>);
static_assert(!std::is_copy_assignable_v<Rows> && !std::is_move_assignable_v<Rows>);

// Each door takes the proof of its stage alone.
template <class Proof>
concept TakesRows = requires(Rows& rows, Proof const& proof) { rows.take(proof, std::uint64_t{1}); };
template <class Proof>
concept GivesRowsBack = requires(Rows& rows, Proof const& proof) { rows.give_back(proof, std::uint64_t{1}); };
static_assert(TakesRows<Taker> && !TakesRows<Giver>);
static_assert(GivesRowsBack<Giver> && !GivesRowsBack<Taker>);

}  // namespace crucible::detail::rows_in_flight_checks
