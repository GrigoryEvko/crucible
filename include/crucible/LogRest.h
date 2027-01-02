#pragma once

// The rest of the metadata log (crucible/MetaLog.h): the time at which the publish stage of the
// background thread gives the pages of its free segments back.
//
//   LogRest log_rest{}       the quiet time of one run of the stage
//   log_rest.note_message()  a message came, so the log is in use
//   log_rest.begins(now)     true one time, at the first park a delay after the first park with no
//                            message
//
// The stage provisions at its start, and when the drain stage tells it of a producer that goes on or
// that begins after a rest (log_tells_ of BackgroundThread).  The drain asks the log after each
// quarter of the ready segments (MetaLog::wants_pages), and after each millisecond in which it waits
// for the detect stage.  So no message and no park is a cause of a step.  The stage takes its steps
// between two messages and between two steps of the packing of a region, until no step finds work.
// While a message or a region waits, a step fills the log only up to a small count
// (MetaLog::RECORD_READY, and BESIDE_READY with small pages), and the other steps come after the work.
//
// A build needs no pages ahead of it.  The build stage copies the records of its work and gives them
// back before it makes the region (crucible/CopiedFloors.h), so their segments are ready again while the
// program records on.  A program that is faster than the stages waits at a full buffer.
//
// A stage with no core of its own makes no page beside a large build and none beside a packing: it
// would take the time from the build stage, and the region would come later.  The program then makes
// the pages that it reaches.
//
// Each time is the time since the start of the stage.  So no function here reads a clock, and the
// check file of the header proves the decisions when it compiles.

#include <fixy/Core.h>
#include <fixy/os/ChunkPurger.h>
#include <foundation/os/PageSource.h>

#include <cstdint>

namespace crucible::detail {

// The work of the publish stage on the memory of the metadata log.
enum class LogWork : uint8_t {
    // The log has the pages that it needs.
    none,
    // The producer gets free segments with pages (MetaLog::provision_step).  The work begins at
    // the start of the stage and at a tell of the drain stage.
    provision,
    // The free segments of a log at rest lose their pages (MetaLog::give_back_step).
    give_back,
};

// The time with no message after which the log is at rest: three decay times of the purge.  A
// stage with no message parks for at most one of them, so the pages go back less than 10 s after
// the last message.
//
// Up to that time, the log keeps each segment that a burst used, so a loop with shorter pauses
// pays for the pages of its log one time.  After a longer rest, the log holds one ready segment
// (MetaLog::REST_READY).  The first ops after it make the drain stage tell this stage.  A producer
// that passes this stage up to then takes a page fault for each 23 records.
inline constexpr ::foundation::os::Nanoseconds kLogRestDelay{3 * ::fixy::pages::kHostChunkDecay.raw()};

// The quiet time of the log in one run of the publish stage.  The thread of the stage owns the object.
class LogRest final {
public:
    // A message came, so the log is not at rest.
    constexpr void note_message() noexcept {
        quiet_since_ = ::fixy::none;
        has_rested_ = false;
    }

    // True when the rest begins at the park at the time now.  It begins one time after a message.  A time
    // before the first park with no message tells nothing, and it starts the count of the delay again.
    // Complexity: O(1).
    [[nodiscard]] constexpr bool begins(::foundation::os::Nanoseconds now) noexcept {
        if (has_rested_) return false;
        for (::foundation::os::Nanoseconds const since : quiet_since_) {
            for (::foundation::os::Nanoseconds const quiet : time_from_(since, now)) {
                has_rested_ = quiet >= kLogRestDelay;
                return has_rested_;
            }
        }
        quiet_since_ = ::fixy::some(now);
        return false;
    }

private:
    [[nodiscard]] static constexpr ::fixy::Option<::foundation::os::Nanoseconds>
    time_from_(::foundation::os::Nanoseconds earlier, ::foundation::os::Nanoseconds now) noexcept {
        return ::fixy::checked_sub(now, earlier);
    }

    // The time of the first park after the last message.
    ::fixy::Option<::foundation::os::Nanoseconds> quiet_since_{};
    bool has_rested_ = false;
};

}  // namespace crucible::detail
