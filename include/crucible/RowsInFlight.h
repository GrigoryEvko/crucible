#pragma once

// The op rows of the works between the detect stage and the build stage of the background
// pipeline (crucible/BackgroundThread.h).
//
//   WorkRowLimit                the limit, which a work names (Demand.h)
//     kSharedRows               the most rows of two works or more at one time
//     most_rows                 the most rows in flight at one time
//   RowsInFlight<Taker, Giver>  the count of the rows in flight, up to the limit
//     has_room_for(taker, rows) true when a work of rows rows can go now
//     take(taker, rows)         counts the rows of a work before its cut
//     give_back(giver, rows)    the build stage has the columns of a work, and its rows ended
//
// Limit
//   The channel between the two stages holds a count of messages, and a message holds between one
//   op and a whole iteration.  So the count of the messages does not bound the memory of the works,
//   and this limit does.  A work alone goes at each size, because a work that never goes would stop
//   the pipeline.  Two works or more hold at most kSharedRows rows together.  So the rows in flight
//   are never more than the larger one of kSharedRows and the longest iteration.
//
//   The records of an op stay in the metadata log until its build copied them.  The log of the
//   default budget holds the records of kLogOps ops with kUsualRecords records each.  The ring can
//   hold TraceRing::CAPACITY of them.  The rest divides into two halves: the works in flight, and
//   the ops that the detector holds for the next iteration.  With more rows in flight, the log fills
//   before the ring, and one op with no record costs the region of its iteration.  A limit of
//   131,072 rows is such a case: a program with iterations of 60,000 ops then loses records behind a
//   build stage that stops for a third of a second, and with this limit it loses none.
//
// Wait
//   The detect stage counts the rows before it cuts the work.  While the work has no room, its ops
//   stay in the held ops of the stage, the batches stay in their channel, and the ring takes the
//   ops.  So each work that exists has its rows in the count.  A full ring refuses an op and loses
//   it, so the limit bounds the memory and not the pace: a build stage that is slower than the
//   program for long enough loses ops at each limit.
//
// Threads
//   The detect stage is the one taker, and the build stage is the one giver.  Each door takes the
//   proof of its stage.  The giver counts the rows with a release after the chunks ended, and the
//   taker reads the count with an acquire.

#include <crucible/IterationDetector.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <foundation/Platform.h>

#include <cstddef>
#include <cstdint>

namespace crucible {

// The limit on the rows of all works in flight.
struct WorkRowLimit {
    // The records of a usual op: two inputs, an output and one more tensor.
    static constexpr uint32_t kUsualRecords = 4;
    static constexpr uint32_t kLogOps = MetaLog::DEFAULT_CAPACITY / kUsualRecords;
    static constexpr uint32_t kSharedRows = (kLogOps - TraceRing::CAPACITY) / 2;
    static constexpr ::fixy::ElementCount most_rows{
        size_t{::fixy::max(kSharedRows, uint32_t{IterationDetector::MAX_PERIOD})}};
};

template <class Taker, class Giver>
class RowsInFlight final : public WorkRowLimit {
public:
    RowsInFlight() noexcept = default;
    RowsInFlight(RowsInFlight const&) = delete("the two stages of one pipeline count in one object");
    RowsInFlight& operator=(RowsInFlight const&) = delete("the two stages of one pipeline count in one object");

    // Complexity: O(1), one load.
    [[nodiscard]] bool has_room_for(Taker const& /*taker*/, uint64_t rows) const noexcept {
        uint64_t const in_flight = taken_ - given_back_.get();
        return in_flight == 0 || in_flight + rows <= kSharedRows;
    }

    // Complexity: O(1).  A work with no room, or one past the longest iteration, is a defect of the
    // taker, and it ends the process in each build.
    void take(Taker const& taker, uint64_t rows) noexcept {
        CRUCIBLE_FATAL_INVARIANT(rows <= IterationDetector::MAX_PERIOD && has_room_for(taker, rows));
        taken_ += rows;
    }

    // Complexity: O(1).
    void give_back(Giver const& /*giver*/, uint64_t rows) noexcept { static_cast<void>(given_back_.bump_by(rows)); }

private:
    // The two counts only grow, so their difference is the rows in flight.  Each one has the line of
    // its writer.
    alignas(64) uint64_t taken_ = 0;
    alignas(64)::fixy::AtomicMonotonic<uint64_t> given_back_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);
};

}  // namespace crucible
