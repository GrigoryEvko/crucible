#pragma once

// The op rows that wait between two stages of the background pipeline
// (crucible/BackgroundThread.h).
//
//   WorkRowLimit                the limit of the works between the detect stage and the build stage
//   RegionRowLimit              the limit of the regions between the build stage and the publish stage
//     kSharedRows               the most rows of two messages or more at one time
//     kMostOfOne                the most rows of one message
//     most_rows                 the most rows in flight at one time
//   RegionRowLimit::rows_of(ops, records)
//                               the rows of a region
//   RowsInFlight<Taker, Giver, Limit>
//                               the count of the rows in flight, up to the limit
//     has_room_for(taker, rows) true when a message of rows rows can go now
//     wait_for_room(ctx, taker, rows, wait)
//                               waits until a message of rows rows can go, for a stage whose tag names
//                               the limit among its cells (fixy/concurrent/StageShape.h)
//     take(taker, rows)         counts the rows of a message
//     give_back(giver, rows)    the next stage is through with the rows of a message
//
// Limit
//   A channel between two stages holds a count of messages, and a message holds between one op and a
//   whole iteration.  So the count of the messages does not bound their memory, and these limits do.
//   A message alone goes at each size, because one that never goes would stop the pipeline.  Two
//   messages or more hold at most kSharedRows rows together.  So the rows in flight are never more
//   than the larger one of kSharedRows and kMostOfOne.
//
// Works
//   The records of an op stay in the metadata log until its build copied them.  The log of the
//   default budget holds the records of kLogOps ops with kUsualRecords records each.  The ring can
//   hold TraceRing::CAPACITY of them.  The rest divides into two halves: the works in flight, and
//   the ops that the detector holds for the next iteration.  With more rows in flight, the log fills
//   before the ring, and one op with no record costs the region of its iteration.  A limit of
//   131,072 rows is such a case: a program with iterations of 60,000 ops then loses records behind a
//   build stage that stops for a third of a second, and with this limit it loses none.
//
//   The detect stage waits for the room before it cuts the work, and it counts the rows when it has
//   the work, because a cut that the host refuses memory gives none.  While the work has no room,
//   its ops stay in the held ops of the stage, the batches stay in their channel, and the ring takes
//   the ops.  So each work in the channel has its rows in the count.  The build stage gives the rows
//   back after the chunks of the work ended.
//
// Regions
//   A region holds no record of the log (crucible/CopiedFloors.h), so the log does not bound the
//   regions that wait for the publish stage.  The publish stage packs a large region for a longer
//   time than a fast program takes for an iteration, and the regions then queue.  This limit bounds
//   the memory of that queue.
//
//   The rows of a region are its records, because its arena holds a copy of each one, and a record is
//   the largest part of it.  An op with few records still takes some hundred bytes, so a region has at
//   least kUsualRecords rows for each op.  The regions that wait hold at most the records of one log
//   of the default budget.  Four regions of 60,000 usual ops go below that limit.  With a limit of
//   three such regions, a program that records an op each 1.4 us fills the ring behind the packing.
//
//   The build stage waits for the room before it builds the region, and it counts the rows when it
//   has the region, because a refused build gives none.  The publish stage gives the rows back when
//   it opens the message of the region.  So the stage has at most one region more, the one that it
//   packs.  BuiltRegion::most_arena_bytes gives the bytes of a count of rows, and the table of the
//   pipeline adds them up (BackgroundThread::list_bounded_parts).
//
// Pace
//   The slowest stage sets the rate of the pipeline, at each limit.  At a full ring the program waits
//   (crucible/RoomWait.h), so a program that stays faster than that stage goes on at its rate after some
//   time.  A program whose setting permits no pause leaves ops out instead.  A limit only sets how long a
//   burst can be.
//
//   Let t be the time between two ops of the program, and s the time of the slowest stage for one op.
//   While s is more than t, each op of the program leaves 1 - t / s ops to wait.  The regions that
//   wait hold 262,144 usual ops, so they cover a burst of 262,144 / (1 - t / s) ops in front of the
//   publish stage.  A stage that takes two times as long as the program gets a burst of 524,288 ops,
//   and one that takes a quarter more gets 1,310,720.  A longer burst fills the works in flight, then
//   the ring, and then the program waits.
//
// Threads
//   The stage before the channel is the one taker, and the stage after it is the one giver.  Each
//   door takes the proof of its stage.  The giver counts the rows with a release, and the taker reads
//   the count with an acquire.

#include <crucible/IterationDetector.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/concurrent/StageShape.h>
#include <foundation/Platform.h>

#include <concepts>
#include <cstddef>
#include <cstdint>

namespace crucible {

// The records of a usual op, two inputs, an output and one more tensor, and the ops whose records
// the log of the default budget then holds.
inline constexpr uint32_t kUsualRecords = 4;
inline constexpr uint32_t kLogOps = MetaLog::DEFAULT_CAPACITY / kUsualRecords;

// The limit on the rows of all works in flight.  A row is an op.
struct WorkRowLimit {
    static constexpr uint32_t kSharedRows = (kLogOps - TraceRing::CAPACITY) / 2;
    static constexpr uint32_t kMostOfOne = IterationDetector::MAX_PERIOD;
    static constexpr ::fixy::ElementCount most_rows{size_t{::fixy::max(kSharedRows, kMostOfOne)}};
};

// The limit on the rows of all regions that wait for the publish stage.  A region has at most the
// records of the largest log.
struct RegionRowLimit {
    static constexpr uint32_t kSharedRows = MetaLog::DEFAULT_CAPACITY;
    static constexpr uint32_t kMostOfOne = MetaLog::MAX_CAPACITY;
    static constexpr ::fixy::ElementCount most_rows{size_t{::fixy::max(kSharedRows, kMostOfOne)}};

    // The rows of a region of a count of ops, at most IterationDetector::MAX_PERIOD, and of the
    // records that they hold.
    [[nodiscard]] static constexpr uint64_t rows_of(uint64_t ops, uint64_t records) noexcept {
        return ::fixy::min(::fixy::max(ops * kUsualRecords, records), uint64_t{kMostOfOne});
    }

    // The most rows of one region in a program whose log has the budget.  The log holds the records of an
    // iteration until the build stage built its region.
    [[nodiscard]] static constexpr ::fixy::ElementCount most_rows_of_one(::fixy::ByteCount log_budget) noexcept {
        return ::fixy::ElementCount{
            size_t{rows_of(uint64_t{IterationDetector::MAX_PERIOD}, MetaLog::capacity_of(log_budget))}};
    }
};

// A limit of this header, or one of a test in the same form.
template <class Limit>
concept IsRowLimit = requires {
    { Limit::kSharedRows } -> std::same_as<uint32_t const&>;
    { Limit::kMostOfOne } -> std::same_as<uint32_t const&>;
    { Limit::most_rows } -> std::same_as<::fixy::ElementCount const&>;
};

template <class Taker, class Giver, IsRowLimit Limit>
class RowsInFlight final : public Limit {
public:
    // The sure room of the give-backs in a proof of a wait (foundation/alloc/PlaceFacts.h).  A
    // give-back is a step of a count, so it waits for nothing.  The taker waits for room.
    static constexpr size_t sure_room = ::fixy::AtomicMonotonic<uint64_t>::sure_room;

    RowsInFlight() noexcept = default;
    RowsInFlight(RowsInFlight const&) = delete("the two stages of one pipeline count in one object");
    RowsInFlight& operator=(RowsInFlight const&) = delete("the two stages of one pipeline count in one object");

    // Complexity: O(1), one load.
    [[nodiscard]] bool has_room_for(Taker const& /*taker*/, uint64_t rows) const noexcept {
        uint64_t const in_flight = taken_ - given_back_.get();
        return in_flight == 0 || in_flight + rows <= Limit::kSharedRows;
    }

    // Waits until a message of rows rows can go.  wait(test, count) is the wait of the stage: it
    // returns when test(count) is true.  The next stage needs nothing of this one for the messages
    // that it has, so it gives their rows back, and the wait ends.  Only the taker takes rows, so the
    // room stays.  The limit is the name of this cell in the loop of the pipeline, and only the
    // context of a stage that names it can wait here.  Complexity: the wait, and one load for each
    // test.
    template <class Ctx, class Wait>
        requires ::fixy::concurrent::CtxWaitsOn<Ctx, Limit>
    void wait_for_room(Ctx const& /*ctx*/, Taker const& taker, uint64_t rows, Wait const& wait) const noexcept {
        wait([&taker, rows](RowsInFlight const& counted) noexcept { return counted.has_room_for(taker, rows); }, *this);
    }

    // Complexity: O(1).  A message with no room, or one with more rows than one can have, is a
    // defect of the taker, and it ends the process in each build.
    void take(Taker const& taker, uint64_t rows) noexcept {
        CRUCIBLE_FATAL_INVARIANT(rows <= Limit::kMostOfOne && has_room_for(taker, rows));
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
