#pragma once

// The watchdog observes a counter, diffs it across a rolling window
// and emits a verdict. It never acts on that verdict. One caller wants
// to demote the scheduling class, another wants to watch without
// touching anything, and a third wants the verdict as an input to
// something else, so the decision to act stays with the caller.
//
// It owns no thread either. A consumer that never calls it pays
// nothing, and a consumer that does calls it from a cold path.
//
// The observation degrades rather than fails: an absent or partially
// loaded telemetry source yields InsufficientData.
//
// Why a count of preemptions stands in for a deadline miss. Under the
// deadline class a thread is preempted when its runtime budget is
// exhausted, when a higher-priority task arrives, or when it yields.
// The hot dispatcher issues no syscalls and does no I/O, so it never
// yields, and no other real-time task shares its control group. Every
// preempt of it is therefore a miss, which makes the count of its
// preemptions a tight upper bound on the real miss count, and it needs
// neither signal plumbing nor parsing of per-task kernel state. The
// count is the involuntary switches of the dispatcher thread only
// (SchedSwitch::preemptions of crucible/perf/SchedSwitch.h): a park of
// a stage of the pipeline, or a switch of another thread of the
// process, is no miss of the dispatcher. The same argument holds for
// the first-in-first-out class. Under the time-shared class preemption
// is ordinary rather than anomalous, and the watchdog belongs disabled.
//
// One thread only. observe() and reset() mutate the window without
// atomics, so a caller with more than one thread serializes outside.
// Do not add atomics inside.
//
// The verdict depends on wall-clock time and on system load, so it is
// not reproducible. Calling the watchdog from a context that must
// replay bit-exactly is a structural error.

#include <crucible/perf/Senses.h>
#include <crucible/warden/Policy.h>
#include <crucible/warden/WatchdogVerdict.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Time.h>
#include <foundation/Platform.h>
#include <foundation/effects/Capability.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible::warden {

// The verdict, WatchdogVerdict, is in crucible/warden/WatchdogVerdict.h.

// The watchdog owns its telemetry source: the Box of the Senses moves into
// the watchdog, and the two end together.  So no object holds a borrow of
// the source that can outlive it.  The source is an Option of a Box, because
// a watchdog with no source is part of the contract: a host without the
// telemetry capability, or a test of the degraded path, gives no source on
// purpose.

// A poll belongs to a background, start-up or test context. The hot
// foreground is rejected.  A poll reads the boot clock, so the gate is
// the gate of the clock reader.
template <typename Ctx>
concept CtxFitsDeadlineWatchdog = ::foundation::effects::IsCtx<Ctx> && ::fixy::time::CtxFitsMonotonicClock<Ctx>;

// Building a watchdog belongs to process startup, because the watchdog
// takes the baseline that the first window is measured against.  The
// build asks for a context that owns the Init atom.  A hot foreground
// context or a background context observes a watchdog that already
// exists.
template <class Ctx>
concept CtxFitsDeadlineWatchdogMint =
    ::foundation::effects::IsCtx<Ctx>
    && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Init>;

class DeadlineWatchdog;

// The telemetry source that a watchdog owns, or no source.
using WatchdogSource = ::fixy::Option<::fixy::Box<::crucible::perf::Senses>>;

// A reading of the boot clock in nanoseconds: the time of an observation.
using BootReading = ::fixy::BootClockBytes<uint64_t>;

// The preemptions between two observations, and the time between the two.
struct ObservedSpan {
    uint64_t misses = 0;
    BootReading::span_type elapsed{0};
};

// The preemptions that a policy tolerates in one window, and the length of
// the window.
struct MissLimit {
    uint64_t budget = 0;
    BootReading::span_type window{0};
};

// The verdict that a span proves under a limit.  A caller observes at its own
// pace, so a span can be much longer than the window of the limit, and the
// count does not tell when each preemption came.
//
//   Healthy           the span is a whole window or longer, and all of it
//                     holds at most one budget.  So each window in it does.
//   Downgrade         the span holds more than one budget for each window
//                     that it takes to cover the span.  So at least one
//                     window holds more than the budget.
//   InsufficientData  the span proves neither.  It is shorter than a window
//                     and within the budget, or it is longer and its
//                     preemptions can lie in one window or in all of them.
//
// A budget or a window of zero turns the watchdog off, and no span proves a
// verdict then.
[[nodiscard]] constexpr WatchdogVerdict judge_span(ObservedSpan const& span, MissLimit const& limit) noexcept {
    if (limit.budget == 0 || limit.window.raw() == 0) return WatchdogVerdict::InsufficientData;
    if (span.misses <= limit.budget) {
        bool const is_whole_window = span.elapsed.raw() >= limit.window.raw();
        return is_whole_window ? WatchdogVerdict::Healthy : WatchdogVerdict::InsufficientData;
    }
    // The product saturates, and no count is above its largest value.  So a
    // product that does not fit proves no Downgrade.
    uint64_t const windows = ::fixy::div_ceil(span.elapsed.raw(), limit.window.raw());
    bool const is_over_in_one_window = span.misses > ::fixy::saturating_mul(limit.budget, windows);
    return is_over_in_one_window ? WatchdogVerdict::Downgrade : WatchdogVerdict::InsufficientData;
}

template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsDeadlineWatchdogMint<Ctx>
[[nodiscard]] constexpr DeadlineWatchdog mint_deadline_watchdog(Ctx const&, WatchdogSource senses,
                                                                const Policy& policy) noexcept;

class DeadlineWatchdog {
    // The constructor is private, and the mint is its one friend.  So a
    // watchdog comes only from a context that owns the Init atom.
    constexpr explicit DeadlineWatchdog(WatchdogSource senses, const Policy& policy) noexcept
        : senses_{std::move(senses)},
          miss_budget_{policy.deadline_miss_budget},
          window_ns_{static_cast<uint64_t>(policy.watchdog_window_sec) * 1000000000ull} {
        // The body is empty on purpose. The telemetry source may still
        // be loading when the watchdog is built, so the first observe()
        // captures the baseline. A window with no start is that pending
        // state.
    }

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsDeadlineWatchdogMint<Ctx>
    friend constexpr DeadlineWatchdog mint_deadline_watchdog(Ctx const&, WatchdogSource senses,
                                                             const Policy& policy) noexcept;

public:
    // The clock read is the boot clock rather than the monotonic clock,
    // because a host suspend freezes the monotonic clock. The window
    // would then never close and the verdict would stay at
    // InsufficientData for as long as the host stayed asleep.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsDeadlineWatchdog<Ctx>
    [[nodiscard]] WatchdogVerdict observe(Ctx const& ctx) noexcept {
        // The reader is new on each call, so its clamp never replaces a
        // reading.
        const auto boot_clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Boot>(ctx);
        return observe_at(
            ctx,
            boot_clock.read(::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx)));
    }

    // The same step, over a boot-clock reading that the caller took.  A
    // failed read counts as no signal.  Only a reader builds a reading, so
    // a caller cannot give a time that the boot clock never returned.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsDeadlineWatchdog<Ctx>
    [[nodiscard]] WatchdogVerdict
    observe_at(Ctx const& /*ctx*/,
               [[maybe_unused]] ::fixy::Result<BootReading, ::foundation::os::Errno> const& now) noexcept {
        // A budget of zero is the opt-out. A window of zero is also
        // treated as off: every elapsed-time test would pass trivially
        // and the verdict would come from an observation covering
        // almost no time at all.
        if (miss_budget_ == 0 || window_ns_ == 0) {
            return WatchdogVerdict::InsufficientData;
        }

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
        // A watchdog with no source has no counter.  A source can also
        // lack the counter, on an older kernel or without the capability
        // to load it.  That is an absence of signal, not evidence of
        // health.  The count comes after the read of the clock, which the
        // caller made.
        CRUCIBLE_LET_ELSE(count, read_preemptions_(), WatchdogVerdict::InsufficientData);

        // A failed read gives no reading, and it counts as no signal.
        CRUCIBLE_LET_ELSE(
            reading,
            now.match([](BootReading const& taken) noexcept { return ::fixy::Option<BootReading>::some(taken); },
                      [](::foundation::os::Errno const&) noexcept { return ::fixy::Option<BootReading>{}; }),
            WatchdogVerdict::InsufficientData);

        // The first reading opens the window.  A count below the baseline
        // comes from another run of the counter.  The preemptions between
        // the two are then unknown, so the reading opens a window as well.
        if (window_start_.is_none() || count < baseline_count_) {
            open_window_(reading, count);
            return WatchdogVerdict::InsufficientData;
        }

        // The boot clock never goes back, so a reading before the start of
        // the window is a reading that the caller kept.  It gives no span,
        // and it counts as no signal as well.
        CRUCIBLE_LET_ELSE(
            elapsed,
            window_start_.match([&reading](BootReading const& start) noexcept { return reading.elapsed_since(start); },
                                []() noexcept { return ::fixy::Option<BootReading::span_type>{}; }),
            WatchdogVerdict::InsufficientData);

        latest_count_ = count;

        // A budget already blown mid-window is reported at once rather
        // than a whole window later, which matters during a storm of
        // misses.  The window is deliberately left running then, so every
        // further call keeps reporting Downgrade until it closes.  A
        // caller that acts on the verdict calls reset() or rebuilds the
        // watchdog against the new policy.
        const WatchdogVerdict verdict =
            judge_span(ObservedSpan{.misses = misses_in_window(), .elapsed = elapsed},
                       MissLimit{.budget = miss_budget_, .window = BootReading::span_type{window_ns_}});

        // The verdict describes the window that just closed, and this
        // reading opens the next one.
        if (elapsed.raw() >= window_ns_) open_window_(reading, count);
        return verdict;
#else
        // Only a build with the BPF substrate defines the scheduler
        // counter.  In a build with no BPF substrate, a Senses attaches no
        // counter, and the watchdog has no signal.
        return WatchdogVerdict::InsufficientData;
#endif
    }

    // Call this after changing the scheduling class, so the next
    // window is measured against the new class rather than the old.
    void reset() noexcept {
        window_start_ = ::fixy::Option<BootReading>{};
        baseline_count_ = 0;
        latest_count_ = 0;
    }

    CRUCIBLE_PURE uint64_t baseline_count() const noexcept { return baseline_count_; }
    CRUCIBLE_PURE uint64_t latest_count() const noexcept { return latest_count_; }
    // The boot-clock reading that opened the window, or no value before the
    // first observation.
    [[nodiscard]] ::fixy::Option<BootReading> window_start() const noexcept { return window_start_; }
    CRUCIBLE_PURE uint32_t miss_budget() const noexcept { return miss_budget_; }
    CRUCIBLE_PURE uint64_t window_ns() const noexcept { return window_ns_; }

    // The preemptions since the start of the open window.  An observation
    // keeps the latest count at or above the baseline.
    CRUCIBLE_PURE uint64_t misses_in_window() const noexcept {
        return ::fixy::saturating_sub<uint64_t>(latest_count_, baseline_count_);
    }

    DeadlineWatchdog(const DeadlineWatchdog&) =
        delete("DeadlineWatchdog owns rolling-window state — copying would shadow window with stale data");
    DeadlineWatchdog& operator=(const DeadlineWatchdog&) =
        delete("DeadlineWatchdog owns rolling-window state — copying would shadow window with stale data");
    DeadlineWatchdog(DeadlineWatchdog&&) noexcept = default;
    DeadlineWatchdog& operator=(DeadlineWatchdog&&) noexcept = default;
    ~DeadlineWatchdog() noexcept = default;

private:
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    // Opens a window at reading, with count as its baseline.
    void open_window_(BootReading const& reading, uint64_t count) noexcept {
        window_start_ = ::fixy::Option<BootReading>::some(reading);
        baseline_count_ = count;
        latest_count_ = count;
    }

    // The count of the preemptions of the dispatcher thread of the source,
    // or none for a watchdog with no source and for a source with no
    // counter.  The read frame of the Box of the source gives the count as
    // a value.
    [[nodiscard]] ::fixy::Option<uint64_t> read_preemptions_() const noexcept {
        return senses_.match(
            [](::fixy::Box<::crucible::perf::Senses> const& senses) noexcept {
                return ::foundation::core::with_view(senses, [](::crucible::perf::Senses const& source) noexcept {
                    return source.sched_switch().map(
                        [](::fixy::Ref<::crucible::perf::SchedSwitch const> sched) noexcept {
                            return sched->preemptions();
                        });
                });
            },
            []() noexcept { return ::fixy::Option<uint64_t>{}; });
    }
#endif

    WatchdogSource senses_{};
    uint32_t miss_budget_ = 0;
    uint64_t window_ns_ = 0;
    ::fixy::Option<BootReading> window_start_{};
    uint64_t baseline_count_ = 0;
    uint64_t latest_count_ = 0;
};

template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsDeadlineWatchdogMint<Ctx>
[[nodiscard]] constexpr DeadlineWatchdog mint_deadline_watchdog(Ctx const&, WatchdogSource senses,
                                                                const Policy& policy) noexcept {
    return DeadlineWatchdog{std::move(senses), policy};
}

// The order a caller steps through after a Downgrade verdict. The
// time-shared class is the floor: below it there is nothing weaker.
// The idle class is not a weaker real-time class but a different
// thing, so it is left alone.
[[nodiscard, gnu::pure]] inline SchedClass demote_one_step(SchedClass c) noexcept {
    switch (c) {
        case SchedClass::Deadline:
            return SchedClass::Fifo;
        case SchedClass::Fifo:
            return SchedClass::Other;
        case SchedClass::RoundRobin:
            return SchedClass::Other;
        case SchedClass::Other:
            return SchedClass::Other;
        case SchedClass::Batch:
            return SchedClass::Other;
        case SchedClass::Idle:
            return SchedClass::Idle;
        default:
            return SchedClass::Other;
    }
}

}  // namespace crucible::warden
