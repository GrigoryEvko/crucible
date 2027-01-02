#pragma once

// The pauses of the program at a full buffer of the recording, for the setting and the status of a Vigil.
//
// The program sleeps when the recording has no room for its next op (crucible/RoomWait.h).  A pause has
// a longest time, and a longest time of zero permits no pause.  The recording then goes on without the op,
// and it leaves whole iterations out while it has no room for one (Vigil::can_hold_ops).
//
// After a pause that ended at its limit, no stage gives room back, such as in a process that a debugger
// holds in part.  The same holds after a pause that a refusal of memory ended.  The next op then does not
// wait for the same cause again.  It waits again only after a stage moved a count
// (BackgroundThread::count_given_room).
//
// The producer thread is the one writer.  Any thread reads the figures, and each figure is right alone.

#include <crucible/RoomWait.h>
#include <fixy/Core.h>
#include <foundation/os/PageSource.h>

#include <cstdint>

namespace crucible {

class RecordPauses final {
public:
    using Time = ::foundation::os::Nanoseconds;

    // The preset of the longest pause: 10 seconds.
    static constexpr Time kPresetLongest{uint64_t{10} * 1000000000};

    // One pause: how it ended, and its time.
    struct Pause {
        RoomEnd end = RoomEnd::no_pipeline;
        Time took{0};
    };

    struct Figures {
        // The count of the pauses, their sum and the longest one.
        uint64_t count = 0;
        Time total{0};
        Time longest{0};
        // The pauses that gave no room before the longest time.
        uint64_t limited = 0;
        // The iterations that the recording left out, because it had no room for a whole one and
        // the program permits no pause.
        uint64_t left_out = 0;
    };

    // The most that a longest pause can be: 146 years.  The deadline of a pause then never passes the
    // last time of the clock, so the time of a pause comes from the time that its deadline has left
    // (Vigil::pause_for_room_).
    static constexpr Time kMostLongest{uint64_t{1} << 62};

    // A longest pause past kMostLongest is kMostLongest.
    explicit RecordPauses(Time longest_allowed) noexcept
        : longest_allowed_{::fixy::min(longest_allowed.raw(), kMostLongest.raw())} {}
    RecordPauses(RecordPauses const&) = delete("the figures belong to one recording");
    RecordPauses& operator=(RecordPauses const&) = delete("the figures belong to one recording");

    [[nodiscard]] Time longest_allowed() const noexcept { return longest_allowed_; }

    // True when the program can wait now.  given_room is the count of the room that the stages gave back.
    [[nodiscard]] bool can_wait(uint64_t given_room) const noexcept {
        return longest_allowed_.raw() != 0 && stalled_at_ != ::fixy::some(given_room);
    }

    // One pause ended.  given_room is the count of the room at its end.
    void note(Pause const& pause, uint64_t given_room) noexcept {
        step_(count_, 1);
        step_(total_, pause.took.raw());
        if (pause.took.raw() > longest_.load_acquire()) longest_.store_release(pause.took.raw());
        if (pause.end == RoomEnd::has_room) return;
        if (pause.end == RoomEnd::limit_passed) step_(limited_, 1);
        stalled_at_ = ::fixy::some(given_room);
    }

    // True when the setting permits no pause at all.
    [[nodiscard]] bool permits_none() const noexcept { return longest_allowed_.raw() == 0; }

    // The recording leaves one iteration out.
    void note_left_out() noexcept { step_(left_out_, 1); }

    [[nodiscard]] Figures figures() const noexcept {
        return Figures{.count = count_.load_acquire(),
                       .total = Time{total_.load_acquire()},
                       .longest = Time{longest_.load_acquire()},
                       .limited = limited_.load_acquire(),
                       .left_out = left_out_.load_acquire()};
    }

private:
    // The producer is the one writer, so a step is a load and a store.
    static void step_(::fixy::Atomic<uint64_t>& cell, uint64_t by) noexcept {
        cell.store_release(::fixy::saturating_add(cell.load_acquire(), by));
    }

    Time const longest_allowed_;
    // The room at the end of the last pause that gave no room.  Only the producer reads it.
    ::fixy::Option<uint64_t> stalled_at_{};
    ::fixy::Atomic<uint64_t> count_{0};
    ::fixy::Atomic<uint64_t> total_{0};
    ::fixy::Atomic<uint64_t> longest_{0};
    ::fixy::Atomic<uint64_t> limited_{0};
    ::fixy::Atomic<uint64_t> left_out_{0};
};

}  // namespace crucible
