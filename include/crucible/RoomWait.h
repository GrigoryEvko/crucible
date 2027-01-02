#pragma once

// The room that the program waits for when a buffer of the recording is full.
//
//   RecordRoom::ask(count, position, produced)   the program waits until the count is at the position
//   RecordRoom::tell(ctx, count, position)       a stage moved the count to the position
//   RecordRoom::told(count)                      the last position that a stage told
//   RecordRoom::forget()                        the program waits no more
//   RoomEnd                                      how a wait ended
//   IterationRoom                                the room for a whole iteration, with no wait
//
// The record of an op needs a slot of the trace ring, and for some ops records and a tail of the
// metadata log (try_record of crucible/ValidatedOp.h).  A forward needs places for its marks
// (crucible/MarkQueue.h).  The stages of the background give these places back.  A program that is
// faster than the stages finds a full buffer, and then it sleeps until a stage gave room
// (BackgroundThread::wait_for_room).  So the recording loses no op and no forward.
//
// Why a program waits
//   1. It gives its ops faster than the slowest stage takes them, for longer than a buffer lasts.  The
//      first region of a program is the usual case, because only its build and its packing take long.
//      An iteration that is equal to the last region gets no build (crucible/RegionBase.h).
//   2. A publish that takes long stops the stages in front of it.  The publish stage takes no commit
//      marker while an iteration waits behind the region that it packs (crucible/CommitMarkers.h).
//      The build stage sends one marker for each batch, so 64 markers fill the channel between the
//      two.  The build stage then waits at a marker, the detect stage at its next cut, and the ring
//      fills.
//   3. An iteration has more records than the log holds.  The detect stage lets go of its first ops
//      then, and the program waits some times in each such iteration.
//
// Why the wait ends
//   1. The room comes.  The drain stage gives slots back at each pop, the publish stage gives records
//      and tails back at each release, and the detect stage gives the marks back with each batch.
//   2. The pipeline is through with each op of the ring.  Then the buffer has room for one op of the
//      largest size: the ring and the tails are free, and the detect stage leaves so much of the log
//      (DetectState::most_held_records).  Each mark that is left then belongs to a forward with no
//      recorded op, which gives no region.  So the end needs no clock.
//   3. The pipeline ends, or no pipeline runs.
//   4. The host refuses the drain stage the memory for one op, or the detect stage the message of a
//      marker.  The program then goes on without the op, and it does not wait for the memory of the host.
//   5. The deadline of the caller passes.  Only a stage that does not run, such as one that a debugger
//      holds, brings a wait to it.
//   A child of a fork has no stage, so it does not wait.
//   No stage takes a lock or a value of the program, so the program can hold each of its own locks
//   while it sleeps.
//
// Protocol
//   One thread waits, the producer of the ring.  It stores the position that it wants, runs
//   fence_seq_cst, and reads what the stages told.  A stage gives the room back, tells its new position
//   with a release store, runs fence_seq_cst, and reads the position that the program wants.  So the
//   program sees what the stage told, or the stage sees the position, and the stage then notifies the
//   event count on which the program sleeps (fixy/concurrent/EventCount.h).  The program asks again before
//   each look, because the stage takes the position back when it is reached.  While nobody waits, a stage
//   pays one store, one fence and one load.
//
//   The program looks at the cells of this object alone, and not at the buffers.  So the closure of its
//   wait holds one small type, and each unit that includes the Vigil compiles faster.
//
// Size of the room
//   The program asks for the room of many ops and not of one.  With the room of one op it would sleep
//   again at each op, and each sleep costs two calls of the kernel.

#include <fixy/Core.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/Futex.h>
#include <foundation/Platform.h>

#include <cstdint>

namespace crucible {

// A count that a stage moves when it gives room back, or when it is through with an op.
enum class RoomCount : uint8_t {
    ring_slots = 0,
    log_records = 1,
    log_tails = 2,
    forward_marks = 3,
    processed_ops = 4,
};

// How a wait for room ended.
enum class RoomEnd : uint8_t {
    // The buffer has room for the op.
    has_room,
    // The deadline passed, and the buffer has no room.
    limit_passed,
    // No stage of this process gives room back.
    no_pipeline,
    // The host refused a stage the memory for the next op, and the buffer has no room.
    no_memory,
};

// The room that the buffers have for a whole iteration, for a program that does not wait
// (BackgroundThread::room_for_iteration).
enum class IterationRoom : uint8_t {
    // A buffer has no room, and the stages are behind.  The program can ask again at its next iteration.
    none,
    // Each buffer has room for the iteration now.  Only the program takes room, so no buffer refuses an
    // op of an iteration of that size, at any speed of the stages.
    whole,
    // A buffer has no room, and the stages give it back only while new ops come.  So the iteration finds
    // its room only while the stages keep pace, and a buffer can refuse an op of it.
    at_pace,
};

// The room that one more op needs in a buffer: the count that a stage moves when it gives places back, the
// least position of that count with room for the op, and the position with room for many ops.
struct NeededRoom {
    RoomCount count = RoomCount::ring_slots;
    uint64_t least = 0;
    uint64_t wanted = 0;
    // The position that the count must reach also when the pipeline is through with each op.  Zero for
    // each buffer that has room for one op then.
    uint64_t floor = 0;

    // The buffer has the head and the capacity, and the op takes the places.  A count never passes the
    // head of its buffer, so the wanted position does not pass it either.
    [[nodiscard]] static constexpr NeededRoom of(RoomCount count, uint64_t head, uint64_t capacity, uint64_t places,
                                                 uint64_t many) noexcept {
        uint64_t const least = ::fixy::saturating_sub(head + places, capacity);
        return NeededRoom{.count = count, .least = least, .wanted = ::fixy::min(head, least + many)};
    }

    // The same room with a floor (floor).
    [[nodiscard]] constexpr NeededRoom with_floor(uint64_t position) const noexcept {
        return NeededRoom{.count = count, .least = least, .wanted = wanted, .floor = position};
    }

    // The position that the program asks for while the count stands at told.  The floor comes first, so
    // the stage wakes the program there too.
    [[nodiscard]] constexpr uint64_t next_position(uint64_t told) const noexcept {
        return told < floor ? ::fixy::min(floor, wanted) : wanted;
    }
};

// The positions that the program waits for, and the event count on which it sleeps.  The program and the
// stages use one object through references to const, so each cell is mutable.
class RecordRoom final {
public:
    // The ops that a wait for slots or for tails asks room for, the records of a wait for records, and the
    // marks of a wait for marks.
    static constexpr uint64_t kOps = 4096;
    static constexpr uint64_t kRecords = 16384;
    static constexpr uint64_t kMarks = 512;

    RecordRoom() noexcept = default;
    RecordRoom(RecordRoom const&) = delete("the program and the stages name one room");
    RecordRoom& operator=(RecordRoom const&) = delete("the program and the stages name one room");

    // The program waits until the count is at the position, or until the pipeline is through with
    // produced ops.  The caller reads what the stages told (told) after the call.  O(1), one fence.
    void ask(RoomCount count, uint64_t position, uint64_t produced) const noexcept {
        store_(count, position);
        store_(RoomCount::processed_ops, produced);
        ::fixy::fence_seq_cst();
    }

    // A run of the pipeline begins, and no stage told anything in it.  The positions of an earlier run
    // can come from a ring or a log that started again.  No stage runs during the call.
    void begin_run() const noexcept {
        for (auto const place : told_.indices())
            told_.with_element(place, [](::fixy::Atomic<uint64_t>& told) noexcept { told.store_release(0); });
    }

    // The program waits no more.
    void forget() const noexcept {
        store_(RoomCount::ring_slots, kNobody);
        store_(RoomCount::log_records, kNobody);
        store_(RoomCount::log_tails, kNobody);
        store_(RoomCount::forward_marks, kNobody);
        store_(RoomCount::processed_ops, kNobody);
    }

    // The last position that a stage told.  The program that sees it also sees the room, because the
    // stage gave the room back before it told the position.
    [[nodiscard]] uint64_t told(RoomCount count) const noexcept { return told_.at(place_of_(count)).load_acquire(); }

    // A stage moved the count to the position, and it wakes the program when that is the position that
    // the program waits for.  O(1), one store, one fence and one load while nobody waits.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    CRUCIBLE_INLINE void tell(Ctx const& ctx, RoomCount count, uint64_t position) const noexcept {
        told_.with_element(place_of_(count),
                           [position](::fixy::Atomic<uint64_t>& told) noexcept { told.store_release(position); });
        ::fixy::fence_seq_cst();
        if (position < target_(count)) [[likely]]
            return;
        store_(count, kNobody);
        events_.notify_all(ctx);
    }

    // A cause ends each wait, and the caller stored it before: the end of the pipeline, or a refusal
    // of memory.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    void tell_end(Ctx const& ctx) const noexcept {
        events_.notify_all(ctx);
    }

    // The wait of the program: until is_over holds or the deadline passes.  is_over asks for its position
    // (ask) before each look at the counts.  The program waits no more after the call.
    template <class Policy, class Ctx, class IsOver>
    [[nodiscard]] ::fixy::concurrent::EventWaitEnd wait(Ctx const& ctx, IsOver const& is_over,
                                                        ::fixy::futex::Deadline const& deadline) const noexcept {
        ::fixy::concurrent::EventWaitEnd const end =
            ::fixy::concurrent::wait_for<Policy>(ctx, events_, is_over, deadline);
        forget();
        return end;
    }

private:
    // No count reaches this position.
    static constexpr uint64_t kNobody = ~uint64_t{0};
    static constexpr std::size_t kCounts = 5;
    using Place = ::fixy::Index<kCounts>;

    [[nodiscard]] static Place place_of_(RoomCount count) noexcept {
        return Place::check(static_cast<uint8_t>(count)).expect("each count has a place");
    }
    [[nodiscard]] CRUCIBLE_INLINE uint64_t target_(RoomCount count) const noexcept {
        return ~inverse_targets_.at(place_of_(count)).load_acquire();
    }
    void store_(RoomCount count, uint64_t position) const noexcept {
        inverse_targets_.with_element(place_of_(count), [position](::fixy::Atomic<uint64_t>& target) noexcept {
            target.store_release(~position);
        });
    }

    // Each cell holds the inverse of its position, so a cell of zero is one that nobody waits on.  They
    // share one line: the program writes it only when it waits, and each stage reads it.
    alignas(64) mutable ::fixy::FixedArray<::fixy::Atomic<uint64_t>, kCounts> inverse_targets_{};
    // The last position of each count.  One stage writes each cell, some times in a millisecond, and the
    // program reads them only when it waits.
    alignas(64) mutable ::fixy::FixedArray<::fixy::Atomic<uint64_t>, kCounts> told_{};
    mutable ::fixy::concurrent::EventCount events_{};
};

}  // namespace crucible
