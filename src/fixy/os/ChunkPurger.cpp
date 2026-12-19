// The bodies of the purger of the host source (fixy/os/ChunkPurger.h): the
// state of the period and the steps of the purge, which take no context.  The
// gates of the doors stay in the header, and each caller shares one body.
// The file issues no system call: the root issues the madvise of each run.

#include <fixy/os/ChunkPurger.h>

#include <foundation/alloc/Purge.h>
#include <foundation/core/Choice.h>
#include <foundation/os/PageSource.h>

#include <cstdint>

namespace fixy::pages {

::foundation::core::Option<::foundation::alloc::PurgeStep>
HostChunkPurger::purge_at_(MonotonicReading const& now) noexcept {
    using Stepped = ::foundation::core::Option<::foundation::alloc::PurgeStep>;
    if (period_start_.is_none()) {
        period_start_ = ::foundation::core::Option<MonotonicReading>::some(now);
        return Stepped{};
    }
    if (last_progress_ == ::foundation::alloc::PurgeProgress::flipped && !is_due_(now)) return Stepped{};
    ::foundation::alloc::PurgeStep const step = ::foundation::alloc::HostChunkPurgeDoor::purge_();
    last_progress_ = step.progress;
    if (step.progress == ::foundation::alloc::PurgeProgress::flipped) {
        period_start_ = ::foundation::core::Option<MonotonicReading>::some(now);
    }
    return Stepped::some(step);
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
    // The arms read a copy of the decay, so they reach no writer of the start
    // of the period.
    ::foundation::os::Nanoseconds const decay = decay_;
    return period_start_.match(
        [decay, &now](MonotonicReading const& start) noexcept {
            return now.elapsed_since(start).match(
                [decay](::foundation::os::Nanoseconds elapsed) noexcept {
                    return elapsed >= decay ? ::foundation::os::Nanoseconds{std::uint64_t{0}}
                                            : ::foundation::os::Nanoseconds{decay.raw() - elapsed.raw()};
                },
                [decay]() noexcept { return decay; });
        },
        [decay]() noexcept { return decay; });
}

bool HostChunkPurger::is_due_(MonotonicReading const& now) const noexcept {
    // The arm reads a copy of the decay, so it reaches no writer of the start
    // of the period.
    ::foundation::os::Nanoseconds const decay = decay_;
    return period_start_.match(
        [decay, &now](MonotonicReading const& start) noexcept {
            return now.elapsed_since(start).match(
                [decay](::foundation::os::Nanoseconds elapsed) noexcept { return elapsed >= decay; },
                []() noexcept { return false; });
        },
        []() noexcept { return false; });
}

}  // namespace fixy::pages
