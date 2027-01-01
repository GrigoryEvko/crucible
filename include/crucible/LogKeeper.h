#pragma once

// The decisions of the publish stage of the background thread on the memory of the metadata
// log (crucible/MetaLog.h).
//
//   LogKeeper keeper{}              the decisions of one run of the stage
//   keeper.note_message()           a message came
//   keeper.take(now, sight)         what the stage does with the log at a park, and the longest
//                                   time of the park
//   keeper.note_tell(now, head, held)  the lead before a build, at a tell of the drain stage
//   look_after(pace, ready)         the time from one look at the log to the next one
//   lead_before_build(pace, held)   the records that come in the build of the held records
//   outruns_the_stages(held, lead)  true when they are too many for the stages
//
// The stage provisions at its start, at the looks of a large build, and when the drain stage tells
// it of a producer that goes on or that begins after a rest (log_tells_ of BackgroundThread).  The
// drain asks the log after each quarter of the ready segments (MetaLog::wants_pages), so no message
// and no other park is a cause of a step.  The stage takes its steps between two messages and
// between two steps of the packing of a region, until no step finds work.  While a message or a
// region waits, a step fills the log only up to a small count (MetaLog::RECORD_READY, and
// BESIDE_READY with small pages), and the other steps come after the work.
// Five states have a rule of their own:
//   before a build  The log holds the records of an iteration up to the end of its build, and the
//                   program goes on in that time.  With small pages, the pages for these records come
//                   before the build, while the stage has no other work and the program records.  At
//                   each tell, the pace of the program and the count of the held records give the
//                   lead.  A slow program thus gets no more pages than it needs.
//   a large build   The build stage makes a large region, and the program can record all the
//                   time.  The stage then looks at the head of the log by itself, and it gives
//                   pages to segments ahead of the producer.  The pace of the producer sets the
//                   time from one look to the next.  The lead of a look is the count of the records
//                   that came since the first look of the build, so at the end of the build it lasts
//                   for about half of the time of the build.  The steps of the packing after it give
//                   the later segments.  A larger lead only raises the peak of the memory.  With small
//                   pages the steps stop at BESIDE_READY, because the lead came before the build.
//                   A stage with no core of its own makes no page in this state and none beside a
//                   packing: it would take the time from the build stage, and the region would come
//                   later.  The program then makes the pages that it reaches past the lead.
//   too fast        More than 5 records come in the time in which the build takes 2.  The stages
//                   cannot follow such a program through a large build, and the trace ring then
//                   refuses ops.  So the program gets no lead and no page beside the build.  Its own
//                   page faults slow it, and the ring refuses fewer ops.
//   its own work    The stage sorts the slots of a region, or it runs the callback of a region.
//                   A sort of a large region takes some milliseconds.  A producer that passes the
//                   ready segments in that time takes segments with no pages, and it pays their
//                   page faults.
//   a rest          The program records nothing.  After kLogRestDelay the stage gives the pages of
//                   the free segments back.
//
// Each time is the time since the start of the stage.  So no function here reads a clock, and the
// check file of the header proves the decisions when it compiles.

#include <crucible/Types.h>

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
    // the start of the stage, at a tell of the drain stage, and at a look of a large build.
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

// The least and the most time from one look to the next.
inline constexpr ::foundation::os::Nanoseconds kLeastLook{uint64_t{1000000}};
inline constexpr ::foundation::os::Nanoseconds kMostLook = ::fixy::pages::kHostChunkDecay;

// The records that the producer appended in a time, and the time.
struct LogPace {
    ::fixy::ElementCount records{0};
    ::foundation::os::Nanoseconds elapsed{0};
};

// The time of a build for each record of its region.  A build takes about 0.29 us for each record and
// for each op, and an op of a usual program has four records.
inline constexpr uint64_t kBuildNanosOfRecord = 360;

// The records that a producer at the pace appends in the build of the held records.  No elapsed time
// tells no pace, and then the lead is none.  A product past the range saturates.  Complexity: O(1).
[[nodiscard]] constexpr ::fixy::ElementCount lead_before_build(LogPace const& pace,
                                                               ::fixy::ElementCount held) noexcept {
    if (pace.elapsed.raw() == 0) return ::fixy::ElementCount{0};
    uint64_t const build = ::fixy::saturating_mul(held.raw(), kBuildNanosOfRecord);
    return ::fixy::ElementCount{::fixy::saturating_mul(build, pace.records.raw()) / pace.elapsed.raw()};
}

// True when more than 5 records of the lead come for each 2 held ones.  The answer does not follow the
// count of the held records, so it stands from the start of an iteration on.  With an op of four records
// in 600 ns the count is 4.8, and the pipeline follows a program of 60,000 ops in an iteration.  With one
// in 500 ns it is 5.8, and the trace ring refuses ops.  Complexity: O(1).
[[nodiscard]] constexpr bool outruns_the_stages(::fixy::ElementCount held, ::fixy::ElementCount lead) noexcept {
    return lead.raw() / 5 > held.raw() / 2;
}

// The time from a look to the next one.  The ready records are the ones that the free segments
// with pages can take.  At the pace they last for a time, and the next look comes after half of
// it.  It comes after two times the elapsed time at the latest, because a pace says little of a
// longer time.  So the looks at a producer that stands still move apart, and the first look after
// it goes on finds its new pace.  That look can come late by the length of the pause, and by a
// decay time at most.  The producer then takes segments without pages up to it, and the message of
// the built region usually comes before.  A product past the range saturates, which only makes the
// time shorter.  Complexity: O(1).
[[nodiscard]] constexpr ::foundation::os::Nanoseconds look_after(LogPace const& pace,
                                                                 ::fixy::ElementCount ready) noexcept {
    uint64_t const elapsed = pace.elapsed.raw();
    uint64_t look = ::fixy::saturating_add(elapsed, elapsed);
    if (pace.records.raw() != 0) {
        uint64_t const half = ready.raw() / 2;
        look = ::fixy::min(look, ::fixy::saturating_mul(half, elapsed) / pace.records.raw());
    }
    return ::foundation::os::Nanoseconds{::fixy::clamp(look, ::fixy::bounds<kLeastLook.raw(), kMostLook.raw()>())};
}

// What the stage sees at a park: whether a large region builds, and in such a build the head of the
// log and the records that its free segments with pages can take.  A turn outside a build reads
// neither of the two.
struct LogSight {
    MetaIndex head{0};
    ::fixy::ElementCount ready{0};
    bool has_large_build = false;
};

// The looks of a build with a producer that goes on come after at most this part of the time since the
// first look, so the lead follows the build.
inline constexpr uint64_t kLookPartOfBuild = 4;

// What the stage does with the log at a park, and the longest time of the park.  A turn with no time has
// work, so the stage does that work and comes back before it parks.  The lead is the count of the records
// that the free segments with pages must take.  The log holds its own count of segments also with none.
// Outside a large build a park alone is no work, because the drain stage tells of each producer that
// needs pages.
struct LogTurn {
    LogWork work = LogWork::none;
    ::foundation::os::Nanoseconds wait = kMostLook;
    ::fixy::ElementCount lead{0};
};

// The decisions of one run of the publish stage.  The thread of the stage owns the object.
class LogKeeper final {
public:
    // A message came, so the log is not at rest, and the looks of the build before it ended.
    constexpr void note_message() noexcept {
        end_looks_();
        quiet_since_ = ::fixy::none;
        has_rested_ = false;
    }

    // The turn of a park at the time now.  While a large region builds, the turn is a look.  Else
    // the turn begins the rest one time, at the first park a delay after the first park with no
    // message.  A time before the one of an earlier turn starts the count of its delay again.
    // Complexity: O(1).
    [[nodiscard]] constexpr LogTurn take(::foundation::os::Nanoseconds now, LogSight const& sight) noexcept {
        if (sight.has_large_build) return look_(now, sight);
        end_looks_();
        if (begins_rest_(now)) return {.work = LogWork::give_back, .wait = ::foundation::os::Nanoseconds{0}};
        return {};
    }

    // The lead of a tell of the drain stage at the time now: the records that come in the build of the
    // held ones, at the pace since the tell before.  The first tell knows no pace.  After a pause the
    // pace is low, and the next tell knows more.  Complexity: O(1).
    [[nodiscard]] constexpr ::fixy::ElementCount note_tell(::foundation::os::Nanoseconds now, MetaIndex head,
                                                           ::fixy::ElementCount held) noexcept {
        ::fixy::Option<::foundation::os::Nanoseconds> const since = time_since_(last_tell_, now);
        uint64_t const records = head.raw() - told_head_.raw();
        last_tell_ = ::fixy::some(now);
        told_head_ = head;
        for (::foundation::os::Nanoseconds const elapsed : since)
            return lead_before_build({.records = ::fixy::ElementCount{records}, .elapsed = elapsed}, held);
        return ::fixy::ElementCount{0};
    }

private:
    [[nodiscard]] static constexpr ::fixy::Option<::foundation::os::Nanoseconds>
    time_from_(::foundation::os::Nanoseconds earlier, ::foundation::os::Nanoseconds now) noexcept {
        return ::fixy::checked_sub(now, earlier);
    }

    constexpr void end_looks_() noexcept {
        first_look_ = ::fixy::none;
        last_look_ = ::fixy::none;
    }

    // The turn of a park in a build.  The first look has no pace, so the next one comes after the least
    // time.  A park can end before its time, and the rest of it is left then.  A look that finds fewer
    // ready records than the lead gives no time, so the stage makes their pages first.  The turn after it
    // is no look, so it gives the time, also when the log has no more free segments.
    [[nodiscard]] constexpr LogTurn look_(::foundation::os::Nanoseconds now, LogSight const& sight) noexcept {
        ::fixy::Option<::foundation::os::Nanoseconds> const since_last = time_since_(last_look_, now);
        for (::foundation::os::Nanoseconds const passed : since_last) {
            if (passed < after_)
                return {.work = LogWork::provision,
                        .wait = ::foundation::os::Nanoseconds{after_.raw() - passed.raw()},
                        .lead = lead_};
            return look_again_(passed, now, sight);
        }
        first_look_ = ::fixy::some(now);
        first_head_ = sight.head;
        keep_look_(now, sight, kLeastLook);
        return {.work = LogWork::provision, .wait = kLeastLook};
    }

    // A look after the first one of the build.
    [[nodiscard]] constexpr LogTurn look_again_(::foundation::os::Nanoseconds passed, ::foundation::os::Nanoseconds now,
                                                LogSight const& sight) noexcept {
        uint64_t const records = sight.head.raw() - head_.raw();
        uint64_t after = look_after({.records = ::fixy::ElementCount{records}, .elapsed = passed}, sight.ready).raw();
        for (::foundation::os::Nanoseconds const build : time_since_(first_look_, now))
            if (records != 0) after = ::fixy::min(after, ::fixy::max(build.raw() / kLookPartOfBuild, kLeastLook.raw()));
        keep_look_(now, sight, ::foundation::os::Nanoseconds{after});
        return {.work = LogWork::provision,
                .wait = lead_.raw() > sight.ready.raw() ? ::foundation::os::Nanoseconds{0} : after_,
                .lead = lead_};
    }

    // Keeps what a look saw, the time from it to the next one, and its lead.
    constexpr void keep_look_(::foundation::os::Nanoseconds now, LogSight const& sight,
                              ::foundation::os::Nanoseconds after) noexcept {
        last_look_ = ::fixy::some(now);
        head_ = sight.head;
        after_ = after;
        lead_ = ::fixy::ElementCount{sight.head.raw() - first_head_.raw()};
    }

    // The time from an earlier turn to now, or none with no such turn or with one after now.
    [[nodiscard]] static constexpr ::fixy::Option<::foundation::os::Nanoseconds>
    time_since_(::fixy::Option<::foundation::os::Nanoseconds> const& earlier,
                ::foundation::os::Nanoseconds now) noexcept {
        for (::foundation::os::Nanoseconds const at : earlier)
            return time_from_(at, now);
        return ::fixy::none;
    }

    [[nodiscard]] constexpr bool begins_rest_(::foundation::os::Nanoseconds now) noexcept {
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

    // The time and the head of the first look of a build and of the last one, the time from the last
    // one to the next one, and the lead of the last one.
    ::fixy::Option<::foundation::os::Nanoseconds> first_look_{};
    MetaIndex first_head_{0};
    ::fixy::Option<::foundation::os::Nanoseconds> last_look_{};
    MetaIndex head_{0};
    ::foundation::os::Nanoseconds after_ = kLeastLook;
    ::fixy::ElementCount lead_{0};
    // The time and the head of the last tell of the drain stage.
    ::fixy::Option<::foundation::os::Nanoseconds> last_tell_{};
    MetaIndex told_head_{0};
    // The time of the first park after the last message.
    ::fixy::Option<::foundation::os::Nanoseconds> quiet_since_{};
    bool has_rested_ = false;
};

}  // namespace crucible::detail
