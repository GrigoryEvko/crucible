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
// The observation degrades rather than fails: a read that gives no count
// yields NoData.
//
// Why a count of preemptions stands in for a deadline miss. Under the
// deadline class a thread is preempted when its runtime budget is
// exhausted, when a higher-priority task arrives, or when it yields.
// The hot dispatcher issues no syscalls and does no I/O, so it never
// yields, and no other real-time task shares its control group. Every
// preempt of it is therefore a miss, which makes the count of its
// preemptions a tight upper bound on the real miss count, and it needs
// no signal plumbing. The count is the involuntary switches of the
// dispatcher thread only, which the kernel keeps for each thread
// (crucible/warden/PreemptionCounter.h): a park of a stage of the
// pipeline, or a switch of another thread of the process, is no miss
// of the dispatcher. The same argument holds for
// the first-in-first-out class. Under the time-shared class preemption
// is ordinary rather than anomalous, and the watchdog belongs disabled.
//
// The claim. Each observation names the claim of the thread that records at
// that time (crucible/warden/RecordingClaim.h), and a window counts one claim.
// An observation of another claim opens a new window, also when the same thread
// took both claims, because the time between the two is no time of a recorder.
//
// The release. An observation after a release finds no recorder and gives
// NoData. So a region that is published after the release gets no verdict on the
// last part of its claim, also when that part was over the budget. A Downgrade
// for work outside the claim would be the other choice, and it would be false.
//
// One observer only. observe() and reset() mutate the window without
// atomics, so a caller with more than one thread serializes outside.
// Do not add atomics inside.
//
// The verdict depends on wall-clock time and on system load, so it is
// not reproducible. Calling the watchdog from a context that must
// replay bit-exactly is a structural error.

#include <crucible/warden/Policy.h>
#include <crucible/warden/PreemptionCounter.h>
#include <crucible/warden/RecordingClaim.h>
#include <crucible/warden/WatchdogVerdict.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Time.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Capability.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible::warden {

// The verdict, WatchdogVerdict, is in crucible/warden/WatchdogVerdict.h.

// The watchdog owns its counter, and a default counter is part of the contract:
// on a host with no /proc, and in a test of the degraded path, each observation
// then gives NoData.

// A poll belongs to a background, start-up or test context. The hot
// foreground is rejected.  A poll reads the boot clock and the count of the
// kernel, so the gate is the gate of the two readers.
template <typename Ctx>
concept CtxFitsDeadlineWatchdog =
    ::foundation::effects::IsCtx<Ctx> && ::fixy::time::CtxFitsMonotonicClock<Ctx> && CtxFitsPreemptionRead<Ctx>;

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

// The preemptions between two counts of a thread, and the two spans of time around them.
// No clock reads at the time of a count, so each count has one clock before it and one
// after it.
struct ObservedSpan {
    uint64_t misses = 0;
    // From the clock after the first count to the clock before the last one.  The counts
    // hold each preemption of this time.
    BootReading::span_type inner{0};
    // From the clock before the first count to the clock after the last one.  Each counted
    // preemption lies in this time.
    BootReading::span_type outer{0};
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
//   Healthy           the inner span is a whole window or longer, and the
//                     counts hold at most one budget.  So each window in it
//                     does.
//   Downgrade         the counts hold more than one budget for each window
//                     that it takes to cover the outer span.  So at least one
//                     window holds more than the budget.
//   InsufficientData  the span proves neither.  It is shorter than a window
//                     and within the budget, or it is longer and its
//                     preemptions can lie in one window or in all of them.
//
// A thread that stalls between a count and its clock makes the outer span
// longer and the inner one shorter.  So a stall can take a verdict away, and
// it never makes one.
//
// A budget or a window of zero turns the watchdog off, and no span proves a
// verdict then.
[[nodiscard]] constexpr WatchdogVerdict judge_span(ObservedSpan const& span, MissLimit const& limit) noexcept {
    if (limit.budget == 0 || limit.window.raw() == 0) return WatchdogVerdict::InsufficientData;
    if (span.misses <= limit.budget) {
        bool const is_whole_window = span.inner.raw() >= limit.window.raw();
        return is_whole_window ? WatchdogVerdict::Healthy : WatchdogVerdict::InsufficientData;
    }
    // The product saturates, and no count is above its largest value.  So a
    // product that does not fit proves no Downgrade.
    uint64_t const windows = ::fixy::div_ceil(span.outer.raw(), limit.window.raw());
    bool const is_over_in_one_window = span.misses > ::fixy::saturating_mul(limit.budget, windows);
    return is_over_in_one_window ? WatchdogVerdict::Downgrade : WatchdogVerdict::InsufficientData;
}

// A read of the boot clock, and a read of a count.
using ClockResult = ::fixy::Result<BootReading, ::foundation::os::Errno>;
using CountResult = ::fixy::Result<CountedPreemptions, NoPreemptionCount>;

// One look at the thread that records: the clock before the read of its count, the read,
// and the clock after it.  A default look holds no reading and no count.
struct ThreadLook {
    ClockResult before = ::fixy::err(::foundation::os::Errno::enodata);
    CountResult counted = ::fixy::err(NoPreemptionCount::no_thread);
    ClockResult after = ::fixy::err(::foundation::os::Errno::enodata);
};

// The look at the thread of the claim that read_claim gives.  read_count(claim) comes
// between two calls of read_clock.  The order is the proof of the two spans of
// ObservedSpan, so it stands in this one place.  read_claim comes again after the count.
// When the two claims are equal, the claim held for the whole read, so the count holds no
// preemption from after a release.  When they differ, the look has no count.
template <class ReadClaim, class ReadClock, class ReadCount>
    requires std::is_nothrow_invocable_r_v<RecordingClaim, ReadClaim const&>
          && std::is_nothrow_invocable_r_v<ClockResult, ReadClock const&>
          && std::is_nothrow_invocable_r_v<CountResult, ReadCount const&, RecordingClaim>
[[nodiscard]] constexpr ThreadLook take_look(ReadClaim const& read_claim, ReadClock const& read_clock,
                                             ReadCount const& read_count) noexcept {
    RecordingClaim const claim = read_claim();
    ClockResult const before = read_clock();
    CountResult counted = read_count(claim);
    bool const is_same_claim = read_claim() == claim;
    ClockResult const after = read_clock();
    if (!is_same_claim)
        return ThreadLook{.before = before, .counted = ::fixy::err(NoPreemptionCount::claim_changed), .after = after};
    return ThreadLook{.before = before, .counted = std::move(counted), .after = after};
}

// The window of the watchdog over the looks at one thread.  It reads no clock and no file,
// so a test gives it each look.
class PreemptionWindow {
public:
    constexpr explicit PreemptionWindow(MissLimit const& limit) noexcept : limit_{limit} {}

    // True for a budget or a window of zero, the opt-out of a policy.  Each look then
    // gives the verdict of no observation.
    [[nodiscard]] constexpr bool is_off() const noexcept { return limit_.budget == 0 || limit_.window.raw() == 0; }

    // The verdict of the time since the window opened.  A read with no count closes the
    // window, because the counts of a claim must go on unbroken in it.  A look with a failed
    // clock, or with a clock that goes back, closes it too and gives the verdict of no
    // observation.  Its count can be the first one of a new claim, and the window of the
    // claim before must not go on to the next count.
    [[nodiscard]] constexpr TimedVerdict judge(ThreadLook const& look) noexcept {
        if (is_off()) return TimedVerdict{};
        CRUCIBLE_LET_ELSE(clocks, clocks_of_(look), close_unobserved_());
        return TimedVerdict{judge_counted_(look.counted, clocks), clocks.before};
    }

    // Closes the window, so the next count opens a new one.
    constexpr void close() noexcept {
        opened_ = ::fixy::none;
        baseline_ = PreemptionCount{0};
    }

    [[nodiscard]] constexpr MissLimit limit() const noexcept { return limit_; }
    // The clock after the count that opened the window, or no value for no open window.
    [[nodiscard]] constexpr ::fixy::Option<BootReading> start() const noexcept {
        return opened_.match(
            [](ClockPair const& clocks) noexcept { return ::fixy::Option<BootReading>::some(clocks.after); },
            []() noexcept { return ::fixy::Option<BootReading>{}; });
    }
    // The count that opened the window, or zero for no open window.
    [[nodiscard]] constexpr PreemptionCount baseline() const noexcept { return baseline_; }

private:
    // The two clocks around one count.
    struct ClockPair {
        BootReading before;
        BootReading after;
    };

    // Closes the window, and gives the verdict of no observation.
    [[nodiscard]] constexpr TimedVerdict close_unobserved_() noexcept {
        close();
        return TimedVerdict{};
    }

    // The clocks of look, or no value when a read failed or when the second one is before
    // the first one.
    [[nodiscard]] static constexpr ::fixy::Option<ClockPair> clocks_of_(ThreadLook const& look) noexcept {
        CRUCIBLE_LET_ELSE(before, reading_of_(look.before), ::fixy::none);
        CRUCIBLE_LET_ELSE(after, reading_of_(look.after), ::fixy::none);
        if (after.elapsed_since(before).is_none()) return ::fixy::none;
        return ::fixy::some(ClockPair{.before = before, .after = after});
    }
    [[nodiscard]] static constexpr ::fixy::Option<BootReading> reading_of_(ClockResult const& read) noexcept {
        return read.match([](BootReading const& taken) noexcept { return ::fixy::Option<BootReading>::some(taken); },
                          [](::foundation::os::Errno const&) noexcept { return ::fixy::Option<BootReading>{}; });
    }

    [[nodiscard]] constexpr WatchdogVerdict judge_counted_(CountResult const& read, ClockPair const& clocks) noexcept {
        return read.match(
            [this, &clocks](CountedPreemptions const& counted) noexcept {
                return counted.match(
                    [this, &clocks](FirstCount const& first) noexcept {
                        open_(clocks, first.count);
                        return WatchdogVerdict::InsufficientData;
                    },
                    [this, &clocks](NextCount const& next) noexcept { return judge_next_(clocks, next.count); });
            },
            [this](NoPreemptionCount) noexcept {
                close();
                return WatchdogVerdict::NoData;
            });
    }

    [[nodiscard]] constexpr WatchdogVerdict judge_next_(ClockPair const& clocks, PreemptionCount count) noexcept {
        // A reset or a failed clock closes the window in the middle of a claim.  The kernel
        // never takes a count back, so a count below the baseline is no count of this
        // window.
        if (opened_.is_none() || count < baseline_) {
            open_(clocks, count);
            return WatchdogVerdict::InsufficientData;
        }

        // The boot clock never goes back, so a look before the start of the window is a
        // look that the caller kept.  It gives no span.
        CRUCIBLE_LET_ELSE(observed, span_to_(clocks, count), WatchdogVerdict::InsufficientData);

        // A budget already blown mid-window is reported at once rather
        // than a whole window later, which matters during a storm of
        // misses.  The window is deliberately left running then, so every
        // further call keeps reporting Downgrade until it closes.  A
        // caller that acts on the verdict calls reset() or rebuilds the
        // watchdog against the new policy.
        WatchdogVerdict const verdict = judge_span(observed, limit_);

        // The verdict describes the window that just closed, and this
        // look opens the next one.
        if (observed.inner.raw() >= limit_.window.raw()) open_(clocks, count);
        return verdict;
    }

    // The span from the start of the window to the look of clocks with count, or no value
    // for a look before the start.
    [[nodiscard]] constexpr ::fixy::Option<ObservedSpan> span_to_(ClockPair const& clocks,
                                                                  PreemptionCount count) const noexcept {
        CRUCIBLE_LET_ELSE(opened, ::fixy::Option<ClockPair>{opened_}, ::fixy::none);
        CRUCIBLE_LET_ELSE(inner, clocks.before.elapsed_since(opened.after), ::fixy::none);
        CRUCIBLE_LET_ELSE(outer, clocks.after.elapsed_since(opened.before), ::fixy::none);
        return ::fixy::some(
            ObservedSpan{.misses = ::fixy::saturating_sub(std::to_underlying(count), std::to_underlying(baseline_)),
                         .inner = inner,
                         .outer = outer});
    }

    // Opens a window at the look of clocks, with count as its baseline.
    constexpr void open_(ClockPair const& clocks, PreemptionCount count) noexcept {
        opened_ = ::fixy::some(clocks);
        baseline_ = count;
    }

    MissLimit limit_{};
    ::fixy::Option<ClockPair> opened_{};
    PreemptionCount baseline_{0};
};

template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsDeadlineWatchdogMint<Ctx>
[[nodiscard]] DeadlineWatchdog mint_deadline_watchdog(Ctx const&, PreemptionCounter counter,
                                                      const Policy& policy) noexcept;

class DeadlineWatchdog {
    // The constructor is private, and the mint is its one friend.  So a
    // watchdog comes only from a context that owns the Init atom.
    explicit DeadlineWatchdog(PreemptionCounter counter, const Policy& policy) noexcept
        : counter_{std::move(counter)},
          window_{MissLimit{.budget = policy.deadline_miss_budget,
                            .window = BootReading::span_type{uint64_t{policy.watchdog_window_sec} * 1000000000}}} {
        // The body is empty on purpose. No thread records yet when the
        // watchdog is built, so the first observation of a claim captures
        // the baseline. A closed window is that pending state.
    }

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsDeadlineWatchdogMint<Ctx>
    friend DeadlineWatchdog mint_deadline_watchdog(Ctx const&, PreemptionCounter counter,
                                                   const Policy& policy) noexcept;

public:
    // The verdict of the time since the last window opened, for the claim that
    // recorder holds.  A claim and a release write the cell on the recording thread
    // while this call runs.
    //
    // The clock read is the boot clock rather than the monotonic clock,
    // because a host suspend freezes the monotonic clock. The window
    // would then never close and the verdict would stay at
    // InsufficientData for as long as the host stayed asleep.
    //
    // A policy that is off reads no clock and no file.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsDeadlineWatchdog<Ctx>
    [[nodiscard]] TimedVerdict observe(Ctx const& ctx, ::fixy::Atomic<RecordingClaim> const& recorder) noexcept {
        if (window_.is_off()) return TimedVerdict{};
        auto const read_clock = [&ctx]() noexcept {
            // The reader is new on each call, so its clamp never replaces a
            // reading.
            auto const boot_clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Boot>(ctx);
            return ClockResult{boot_clock.read(
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx))};
        };
        auto const read_claim = [&recorder]() noexcept {
            // The fence keeps the second read of the cell behind the read of the file.
            ::foundation::core::fence_seq_cst();
            return recorder.load_acquire();
        };
        auto const read_count = [this, &ctx](RecordingClaim claim) noexcept -> CountResult {
            return counter_.read(ctx, claim);
        };
        return window_.judge(take_look(read_claim, read_clock, read_count));
    }

    // Call this after changing the scheduling class, so the next
    // window is measured against the new class rather than the old.
    void reset() noexcept { window_.close(); }

    // The open window, with the limit of the policy.
    [[nodiscard]] PreemptionWindow const& window() const& noexcept { return window_; }
    void window() const&& = delete("the window of a temporary watchdog ends at the end of the full expression");

    DeadlineWatchdog(const DeadlineWatchdog&) =
        delete("DeadlineWatchdog owns rolling-window state — copying would shadow window with stale data");
    DeadlineWatchdog& operator=(const DeadlineWatchdog&) =
        delete("DeadlineWatchdog owns rolling-window state — copying would shadow window with stale data");
    DeadlineWatchdog(DeadlineWatchdog&&) noexcept = default;
    DeadlineWatchdog& operator=(DeadlineWatchdog&&) noexcept = default;
    ~DeadlineWatchdog() noexcept = default;

private:
    PreemptionCounter counter_{};
    PreemptionWindow window_;
};

template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsDeadlineWatchdogMint<Ctx>
[[nodiscard]] DeadlineWatchdog mint_deadline_watchdog(Ctx const&, PreemptionCounter counter,
                                                      const Policy& policy) noexcept {
    return DeadlineWatchdog{std::move(counter), policy};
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
