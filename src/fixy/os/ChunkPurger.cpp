// The bodies of the purger of the host source (fixy/os/ChunkPurger.h): the
// state of the period and the steps of the purge, which take no context.  The
// gates of the doors stay in the header, and each caller shares one body.
// The file issues no system call: the root gives the pages back.

#include <fixy/os/ChunkPurger.h>

#include <foundation/alloc/Purge.h>
#include <foundation/core/Choice.h>
#include <foundation/os/PageSource.h>

#include <cstdint>

namespace fixy::pages {

namespace {

// The rest of the time from the start to now, or zero when it passed.  A reading before the start
// gives the whole time.
[[nodiscard]] ::foundation::os::Nanoseconds rest_of(MonotonicReading const& start, ::foundation::os::Nanoseconds time,
                                                    MonotonicReading const& now) noexcept {
    return now.elapsed_since(start).match(
        [time](::foundation::os::Nanoseconds elapsed) noexcept {
            return elapsed >= time ? ::foundation::os::Nanoseconds{std::uint64_t{0}}
                                   : ::foundation::os::Nanoseconds{time.raw() - elapsed.raw()};
        },
        [time]() noexcept { return time; });
}

// True when the time passed from the start to now.  A reading before the start is not late.
[[nodiscard]] bool has_passed(::foundation::core::Option<MonotonicReading> const& start,
                              ::foundation::os::Nanoseconds time, MonotonicReading const& now) noexcept {
    return start.match(
        [time, &now](MonotonicReading const& from) noexcept {
            return now.elapsed_since(from).match(
                [time](::foundation::os::Nanoseconds elapsed) noexcept { return elapsed >= time; },
                []() noexcept { return false; });
        },
        []() noexcept { return false; });
}

}  // namespace

HostChunkPurger::~HostChunkPurger() {
    if (box_start_.is_some()) ::foundation::alloc::HostChunkPurgeDoor::close_boxes_();
}

::foundation::core::Option<::foundation::alloc::PurgeStep>
HostChunkPurger::purge_at_(MonotonicReading const& now) noexcept {
    using Stepped = ::foundation::core::Option<::foundation::alloc::PurgeStep>;
    if (period_start_.is_none()) {
        period_start_ = ::foundation::core::Option<MonotonicReading>::some(now);
        return Stepped{};
    }
    if (last_progress_ == ::foundation::alloc::PurgeProgress::flipped && !has_passed(period_start_, decay_, now)) {
        if (has_passed(box_start_, box_wait_, now)) serve_boxes_(now);
        return Stepped{};
    }
    serve_boxes_(now);
    ::foundation::alloc::PurgeStep const step = ::foundation::alloc::HostChunkPurgeDoor::purge_();
    last_progress_ = step.progress;
    if (step.progress == ::foundation::alloc::PurgeProgress::flipped) {
        period_start_ = ::foundation::core::Option<MonotonicReading>::some(now);
        // A heap with a due page fills its boxes after the flip.  A heap whose step goes on fills them too, and
        // it tells no due page of this flip.  With neither one, the next look is the one of the next step.
        bool const awaits_boxes = step.has_due_pages || has_step_rest_;
        if (box_wait_ > kBoxWait) box_wait_ = awaits_boxes ? kBoxWait : decay_;
        has_step_rest_ = false;
    }
    return Stepped::some(step);
}

void HostChunkPurger::serve_boxes_(MonotonicReading const& now) noexcept {
    switch (::foundation::alloc::HostChunkPurgeDoor::serve_boxes_()) {
        case ::foundation::alloc::BoxService::has_rest:
            box_wait_ = ::foundation::os::Nanoseconds{std::uint64_t{0}};
            break;
        case ::foundation::alloc::BoxService::step_goes_on:
            box_wait_ = kBoxWait;
            has_step_rest_ = true;
            break;
        case ::foundation::alloc::BoxService::served_each:
            box_wait_ = kBoxWait;
            break;
        case ::foundation::alloc::BoxService::found_none:
        default:
            // A wait of a decay time or more ends at a flip, so it grows no more.
            if (box_wait_.raw() == 0) {
                box_wait_ = kBoxWait;
            } else if (box_wait_ < decay_) {
                box_wait_ = ::foundation::os::Nanoseconds{2 * box_wait_.raw()};
            }
            break;
    }
    box_start_ = ::foundation::core::Option<MonotonicReading>::some(now);
}

::foundation::alloc::PurgeCensus HostChunkPurger::trim_() noexcept {
    ::foundation::alloc::PurgeCensus total{};
    std::uint32_t flips = 0;
    while (flips < 2) {
        ::foundation::alloc::PurgeStep const step = ::foundation::alloc::HostChunkPurgeDoor::purge_();
        total = ::foundation::alloc::add_census(total, step.census);
        if (step.progress == ::foundation::alloc::PurgeProgress::flipped) ++flips;
    }
    last_progress_ = ::foundation::alloc::PurgeProgress::flipped;
    return total;
}

::foundation::os::Nanoseconds HostChunkPurger::time_to_next_step(MonotonicReading const& now) const noexcept {
    if (period_start_.is_none() || last_progress_ == ::foundation::alloc::PurgeProgress::carried) {
        return ::foundation::os::Nanoseconds{std::uint64_t{0}};
    }
    // The arms read copies of the two times, so they reach no writer of the period.
    ::foundation::os::Nanoseconds const decay = decay_;
    ::foundation::os::Nanoseconds const box_wait = box_wait_;
    ::foundation::os::Nanoseconds const step = period_start_.match(
        [decay, &now](MonotonicReading const& start) noexcept { return rest_of(start, decay, now); },
        [decay]() noexcept { return decay; });
    return box_start_.match(
        [box_wait, step, &now](MonotonicReading const& start) noexcept {
            ::foundation::os::Nanoseconds const look = rest_of(start, box_wait, now);
            return look < step ? look : step;
        },
        [step]() noexcept { return step; });
}

}  // namespace fixy::pages
