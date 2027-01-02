#pragma once

// The turns of the purge of the host of the publish stage of the background
// thread (fixy/os/ChunkPurger.h).
//
//   HostPurgeTurn turn{ctx}         the turns of one publish stage, with the
//                                   reader of CLOCK_MONOTONIC of its thread
//   turn.take(ctx)                  one bounded step of the purge when it is
//                                   due, and the time to the next step
//   turn.deadline_after(ctx, wait)  the deadline of a park of that time
//   turn.time_of_turn()             the time from the first turn to the last one,
//                                   or none, for the rest of the metadata log
//                                   at the same parks (crucible/LogRest.h)
//
// The publish stage of one pipeline of the process holds the purger.  The
// stage of another pipeline gets none from its mint, and a stage whose host
// refuses the block of the purger gets none too.  Such a stage mints again one
// decay time later, and not at each message, because a refused take can wait
// for the turn of another take.  The stage that holds the purger returns the
// memory of the whole process, so the other one loses nothing while it rests.
// The class is no template, and its bodies are in a unit of their own
// (src/BackgroundThreadPurge.cpp), so the pipeline unit
// src/BackgroundThread.cpp holds none of their code.

#include <crucible/BackgroundThread.h>

#include <fixy/Core.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Time.h>
#include <foundation/os/PageSource.h>

namespace crucible::detail {

// The turns of the purge of the host of one publish stage.  The thread of
// the stage owns it: the reader of the clock stays on that thread.
class HostPurgeTurn final {
public:
    explicit HostPurgeTurn(MakeRegionCtx const& ctx) noexcept;

    HostPurgeTurn(HostPurgeTurn const&) = delete("a turn holds the reader of the clock of its stage");
    HostPurgeTurn& operator=(HostPurgeTurn const&) = delete("a turn holds the reader of the clock of its stage");
    ~HostPurgeTurn() = default;

    // One turn: one bounded step of the purge when it is due, and the time to
    // the next step.  The step runs on the purger in its slot, in the frame of the
    // slot.  A turn with no purger purges nothing, and its time ends at the next
    // mint.  A failed read of the clock purges nothing and waits one decay time.
    // The time is zero while a generation is carried, and the stage then takes
    // the next turn with no park.  Complexity: one read of the clock and one
    // bounded step of the purge of the host, or one mint in a decay time.
    [[nodiscard]] ::foundation::os::Nanoseconds take(MakeRegionCtx const& ctx) noexcept;

    // The deadline of a park, wait after now, or none when a read of the clock
    // fails.
    [[nodiscard]] ::fixy::Option<::fixy::futex::Deadline>
    deadline_after(MakeRegionCtx const& ctx, ::foundation::os::Nanoseconds wait) const noexcept;

    // The time of CLOCK_MONOTONIC from the first turn that read the clock to the
    // last turn, or none when the last turn read no clock.  It reads no clock, so
    // a park that took a turn first pays one read less.  O(1).
    [[nodiscard]] ::fixy::Option<::foundation::os::Nanoseconds> time_of_turn() const noexcept;

private:
    // The time from now to the next mint of a stage with no purger, and zero
    // when the mint is due.  O(1).
    [[nodiscard]] ::foundation::os::Nanoseconds
    rest_of_the_mint_(::fixy::pages::MonotonicReading const& now) const noexcept;

    ::fixy::Option<::fixy::Box<::fixy::pages::HostChunkPurger, ::fixy::UntilReplaced>> purger_{};
    // The readings of the first turn, of the last one and of the last mint.
    ::fixy::Option<::fixy::pages::MonotonicReading> first_{};
    ::fixy::Option<::fixy::pages::MonotonicReading> last_{};
    ::fixy::Option<::fixy::pages::MonotonicReading> asked_{};
    ::fixy::time::ClockReader<::fixy::ClockSource_v::Monotonic> const clock_;
};

}  // namespace crucible::detail
