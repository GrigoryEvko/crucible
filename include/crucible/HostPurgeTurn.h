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
//                                   or none, for the decisions of the same
//                                   parks on the metadata log
//                                   (crucible/LogKeeper.h)
//
// The publish stage of one pipeline of the process holds the purger.  The
// stage of another pipeline mints it again at each turn, so it takes the
// purger when the stage that held it ends.  The class is no template, and its
// bodies are in a unit of their own (src/BackgroundThreadPurge.cpp), so the
// pipeline unit src/BackgroundThread.cpp holds none of their code.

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
    // slot.  A stage with no purger, and a failed read of the clock, purge
    // nothing and wait one decay time.  The time is zero while a generation is
    // carried, and the stage then takes the next turn with no park.  Complexity:
    // one read of the clock and one bounded step of the purge of the host.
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
    ::fixy::Option<::fixy::Box<::fixy::pages::HostChunkPurger, ::fixy::UntilReplaced>> purger_{};
    // The readings of the first turn and of the last one.
    ::fixy::Option<::fixy::pages::MonotonicReading> first_{};
    ::fixy::Option<::fixy::pages::MonotonicReading> last_{};
    ::fixy::time::ClockReader<::fixy::ClockSource_v::Monotonic> const clock_;
};

}  // namespace crucible::detail
