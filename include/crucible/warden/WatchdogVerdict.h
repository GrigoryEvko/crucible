#pragma once

// The verdict of the deadline watchdog (crucible/warden/DeadlineWatchdog.h).
//
// The runtime hub stores and returns a verdict, and it names no member of
// the watchdog, so the verdict has a header of its own.  VerdictLog is what the
// hub publishes: the last verdict, and the count of the observations of each one.
//
// The watchdog observes when a region is published, and a steady replay
// publishes none.  So a verdict can be old, and TimedVerdict holds the time of
// its observation.  A reader gives its own time and the most age that it
// believes, and an older verdict reads as NoData.

#include <fixy/Core.h>
#include <fixy/os/ClockSource.h>
#include <foundation/core/Atomic.h>

#include <cstdint>
#include <utility>

namespace crucible::warden {

// NoData and InsufficientData carry no information about the health of the
// thread.  A caller must not read one as "healthy" and must not act on it.
enum class WatchdogVerdict : uint8_t {
    // No count came: no thread records, the thread ended, a read of the count or of the
    // clock failed, or the policy is off.
    NoData = 0,
    InsufficientData = 1,  // a count came, and the observed time proves neither verdict
    Healthy = 2,  // each window of the observed time is within the budget
    Downgrade = 3,  // a window of the observed time is over the budget, and a weaker class is advised
};

[[nodiscard, gnu::pure]] constexpr ::fixy::TextView watchdog_verdict_name(WatchdogVerdict v) noexcept {
    switch (v) {
        case WatchdogVerdict::NoData:
            return "NoData";
        case WatchdogVerdict::InsufficientData:
            return "InsufficientData";
        case WatchdogVerdict::Healthy:
            return "Healthy";
        case WatchdogVerdict::Downgrade:
            return "Downgrade";
        default:
            return "Invalid";
    }
}

// A reading of the boot clock in nanoseconds: the time of an observation.
using BootReading = ::fixy::BootClockBytes<uint64_t>;

// A verdict and the time of its observation in one word, so one atomic store
// publishes the two together.  The low two bits hold the verdict, and the others
// hold the nanoseconds of the boot clock, which fit them for 146 years.  A default
// value is NoData of no observation.
class TimedVerdict {
public:
    constexpr TimedVerdict() noexcept = default;
    constexpr TimedVerdict(WatchdogVerdict verdict, BootReading const& observed) noexcept
        : word_{(::fixy::min(observed.peek(), kMostNanoseconds) << kVerdictBits) | std::to_underlying(verdict)} {}

    // The verdict at now for a reader that believes a verdict up to most_age.  An older
    // one, one of no observation and one after now all give NoData.
    [[nodiscard]] constexpr WatchdogVerdict verdict_at(BootReading const& now,
                                                       BootReading::span_type most_age) const noexcept {
        bool const is_young =
            age_at(now).match([most_age](BootReading::span_type age) noexcept { return age <= most_age; },
                              []() noexcept { return false; });
        return is_young ? verdict_when_observed() : WatchdogVerdict::NoData;
    }

    // The verdict at the time of its observation, for the observer itself.
    [[nodiscard]] constexpr WatchdogVerdict verdict_when_observed() const noexcept {
        return ::fixy::enum_from<WatchdogVerdict>(::fixy::wrapping_narrow<uint8_t>(word_ & kVerdictMask))
            .value_or(WatchdogVerdict::NoData);
    }

    // True when an observation gave this value.
    [[nodiscard]] constexpr bool is_observed() const noexcept { return (word_ >> kVerdictBits) != 0; }

    // The time from the observation to now, or no value for a verdict of no
    // observation and for a reading before the observation.
    [[nodiscard]] constexpr ::fixy::Option<BootReading::span_type> age_at(BootReading const& now) const noexcept {
        if (!is_observed()) return ::fixy::none;
        return ::fixy::checked_sub(BootReading::span_type{now.peek()}, BootReading::span_type{word_ >> kVerdictBits});
    }

    [[nodiscard]] friend constexpr bool operator==(TimedVerdict, TimedVerdict) noexcept = default;

private:
    static constexpr uint32_t kVerdictBits = 2;
    static constexpr uint64_t kVerdictMask = 3;
    static constexpr uint64_t kMostNanoseconds = ::fixy::max_of<uint64_t> >> kVerdictBits;

    uint64_t word_ = 0;
};

// The last verdict of a watchdog and the count of the observations of each verdict.  The
// observer adds, and each thread reads with an acquire load.  The counts rise one at a
// time, so a reader can see a last verdict whose count comes a moment later.
class VerdictLog {
    // The count of verdict in log.
    [[nodiscard]] static auto& count_cell_(auto& log CRUCIBLE_LIFETIMEBOUND, WatchdogVerdict verdict) noexcept {
        switch (verdict) {
            case WatchdogVerdict::NoData:
                return log.no_data_;
            case WatchdogVerdict::InsufficientData:
                return log.insufficient_;
            case WatchdogVerdict::Healthy:
                return log.healthy_;
            case WatchdogVerdict::Downgrade:
                return log.downgrade_;
            default:
                ::fixy::fatal("a watchdog verdict is one of the four verdicts");
        }
    }

    static void count_cell_(auto const&& log, WatchdogVerdict verdict) =
        delete("a count of a temporary log ends at the end of the full expression");

public:
    // Adds one observation.
    void add(TimedVerdict observed) noexcept {
        last_.store_release(observed);
        static_cast<void>(count_cell_(*this, observed.verdict_when_observed()).fetch_add_acq_rel(uint32_t{1}));
    }

    [[nodiscard]] TimedVerdict last() const noexcept { return last_.load_acquire(); }
    [[nodiscard]] uint32_t count_of(WatchdogVerdict verdict) const noexcept {
        return count_cell_(*this, verdict).load_acquire();
    }

private:
    ::fixy::Atomic<TimedVerdict> last_{TimedVerdict{}};
    ::fixy::Atomic<uint32_t> no_data_{};
    ::fixy::Atomic<uint32_t> insufficient_{};
    ::fixy::Atomic<uint32_t> healthy_{};
    ::fixy::Atomic<uint32_t> downgrade_{};
};

}  // namespace crucible::warden
