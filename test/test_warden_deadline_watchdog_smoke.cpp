// Each watchdog built below but one is given no observation source,
// which is how it is constructed in a unit test and on a machine without
// the kernel support.  In that configuration it must report that it has
// no signal, rather than reporting health it cannot have measured.  The
// case of a failed clock read also loads the scheduler source where the
// host lets it.

#include <crucible/perf/Senses.h>
#include <crucible/warden/DeadlineWatchdog.h>
#include <crucible/warden/Policy.h>
#include <fixy/Ctx.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Time.h>

#include <cstdint>
#include <expected>
#include <system_error>
#include <type_traits>
#include <utility>
#include "perf_capabilities.h"
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

// The two constants below are asserted here because this file is
// their only consumer, and an unused constant is an error under the
// project's warning flags.
static_assert(crucible::perf::TIMELINE_MASK == crucible::perf::TIMELINE_CAPACITY - 1,
              "TIMELINE_MASK is the cyclic-mask companion to TIMELINE_CAPACITY");
static_assert(crucible::perf::PMU_SAMPLE_MASK == crucible::perf::PMU_SAMPLE_CAPACITY - 1,
              "PMU_SAMPLE_MASK is the cyclic-mask companion to PMU_SAMPLE_CAPACITY");

namespace {

using crucible::warden::DeadlineWatchdog;
using crucible::warden::Policy;
using crucible::warden::SchedClass;
using crucible::warden::WatchdogVerdict;
using crucible::warden::demote_one_step;
using crucible::warden::mint_deadline_watchdog;
using crucible::warden::watchdog_verdict_name;

// Each watchdog below comes from the mint, with a startup context from
// the test door.  So each block also instantiates the mint at run time.
// Each poll runs under a test context from the same door.
const ::fixy::ColdInitCtx startup{::foundation::effects::testing::init()};
const ::fixy::TestRunnerCtx runner{::foundation::effects::testing::test()};

static_assert(static_cast<int>(WatchdogVerdict::InsufficientData) == 0,
              "InsufficientData must be the zero sentinel — default-construction "
              "of a verdict-typed field gives 'no signal' rather than a false "
              "Healthy");
static_assert(static_cast<int>(WatchdogVerdict::Healthy) == 1, "Healthy ordinal pinned for stable serialization");
static_assert(static_cast<int>(WatchdogVerdict::Downgrade) == 2, "Downgrade ordinal pinned for stable serialization");
static_assert(sizeof(WatchdogVerdict) == 1, "WatchdogVerdict packs into one byte (uint8_t underlying)");

static_assert(!std::is_copy_constructible_v<DeadlineWatchdog>,
              "DeadlineWatchdog rolling-window state must not be copied; "
              "copying would shadow a stale window over a new one");
static_assert(!std::is_copy_assignable_v<DeadlineWatchdog>, "see copy-ctor rationale");
static_assert(std::is_move_constructible_v<DeadlineWatchdog>,
              "A watchdog must be movable into the state struct that owns it.");
static_assert(std::is_move_assignable_v<DeadlineWatchdog>, "see move-ctor rationale");
static_assert(sizeof(DeadlineWatchdog) <= 64, "A watchdog must fit in one cache line, because callers place it "
                                              "on the stack beside other hot state.");

// The oracle of judge_span tries each placement of the preemptions of a span.
// The span is a run of cells of one time unit, and a placement gives each cell
// 0 to kMostMisses preemptions.  Its code holds the count of each cell as one
// digit of the base kMostMisses + 1.
constexpr std::uint64_t kMostCells = 5;
constexpr std::uint64_t kMostMisses = 5;
constexpr std::uint64_t kMostBudget = 2;
constexpr std::uint64_t kMostWindow = 3;

// The preemptions of the cells from first to the cell before last, in the
// placement of code.
[[nodiscard]] std::uint64_t misses_between(std::uint64_t code, std::uint64_t first, std::uint64_t last) noexcept {
    std::uint64_t sum = 0;
    for (std::uint64_t cell = 0; cell < last; ++cell) {
        if (cell >= first) sum += code % (kMostMisses + 1);
        code /= kMostMisses + 1;
    }
    return sum;
}

// The preemptions of the fullest window of the placement of code.
[[nodiscard]] std::uint64_t fullest_window(std::uint64_t code, std::uint64_t cells, std::uint64_t window) noexcept {
    std::uint64_t fullest = 0;
    for (std::uint64_t start = 0; start < cells; ++start) {
        fullest = ::fixy::max(fullest, misses_between(code, start, ::fixy::min(start + window, cells)));
    }
    return fullest;
}

// The verdict that holds for each placement of misses in cells, or
// InsufficientData when the placements differ.  Complexity: linear in the
// placements.
[[nodiscard]] WatchdogVerdict judge_each_placement(std::uint64_t misses, std::uint64_t cells, std::uint64_t budget,
                                                   std::uint64_t window) noexcept {
    std::uint64_t codes = 1;
    for (std::uint64_t cell = 0; cell < cells; ++cell)
        codes *= kMostMisses + 1;
    bool is_each_over = true;
    bool is_each_within = true;
    for (std::uint64_t code = 0; code < codes; ++code) {
        if (misses_between(code, 0, cells) != misses) continue;
        bool const is_over = fullest_window(code, cells, window) > budget;
        is_each_over = is_each_over && is_over;
        is_each_within = is_each_within && !is_over;
    }
    if (is_each_over) return WatchdogVerdict::Downgrade;
    return is_each_within && cells >= window ? WatchdogVerdict::Healthy : WatchdogVerdict::InsufficientData;
}

// The number of spans for which judge_span and the oracle give two verdicts.
[[nodiscard]] int count_verdicts_against_oracle() noexcept {
    using Span = crucible::warden::BootReading::span_type;
    int failures = 0;
    for (std::uint64_t cells = 1; cells <= kMostCells; ++cells) {
        for (std::uint64_t window = 1; window <= kMostWindow; ++window) {
            for (std::uint64_t budget = 1; budget <= kMostBudget; ++budget) {
                for (std::uint64_t misses = 0; misses <= kMostMisses; ++misses) {
                    WatchdogVerdict const judged = crucible::warden::judge_span(
                        crucible::warden::ObservedSpan{.misses = misses, .elapsed = Span{cells}},
                        crucible::warden::MissLimit{.budget = budget, .window = Span{window}});
                    WatchdogVerdict const expected = judge_each_placement(misses, cells, budget, window);
                    if (judged == expected) continue;
                    ::fixy::report(::fixy::Sink::Err,
                                   "{} misses in {} units with {} for each {} units: judge_span gives {}, and the "
                                   "placements give {}\n",
                                   misses, cells, budget, window, watchdog_verdict_name(judged),
                                   watchdog_verdict_name(expected));
                    ++failures;
                }
            }
        }
    }
    return failures;
}

}  // namespace

int main() {
    int failures = 0;
    int load_verdict = 0;

    if (watchdog_verdict_name(WatchdogVerdict::InsufficientData) != ::fixy::TextView{"InsufficientData"}) {
        ::fixy::report(::fixy::Sink::Err, "watchdog_verdict_name(InsufficientData) wrong: {}\n",
                       watchdog_verdict_name(WatchdogVerdict::InsufficientData));
        ++failures;
    }
    if (watchdog_verdict_name(WatchdogVerdict::Healthy) != ::fixy::TextView{"Healthy"}) {
        ::fixy::report(::fixy::Sink::Err, "watchdog_verdict_name(Healthy) wrong: {}\n",
                       watchdog_verdict_name(WatchdogVerdict::Healthy));
        ++failures;
    }
    if (watchdog_verdict_name(WatchdogVerdict::Downgrade) != ::fixy::TextView{"Downgrade"}) {
        ::fixy::report(::fixy::Sink::Err, "watchdog_verdict_name(Downgrade) wrong: {}\n",
                       watchdog_verdict_name(WatchdogVerdict::Downgrade));
        ++failures;
    }

    // A verdict claims only what holds for each placement of the counted
    // preemptions in the observed time.
    failures += count_verdicts_against_oracle();

    // With no observation source the verdict never changes, however
    // many times it is asked for.
    {
        Policy policy = Policy::production();  // a nonzero budget
        DeadlineWatchdog watchdog = mint_deadline_watchdog(startup, /*senses=*/::fixy::none, policy);
        for (int i = 0; i < 5; ++i) {
            const auto v = watchdog.observe(runner);
            if (v != WatchdogVerdict::InsufficientData) {
                ::fixy::report(::fixy::Sink::Err,
                               "a watchdog with no source should return "
                               "InsufficientData; got {} on iteration {}\n",
                               watchdog_verdict_name(v), i);
                ++failures;
            }
        }
        // No counter was ever read, so no baseline was ever taken and
        // every diagnostic is still at its initial value.
        if (watchdog.baseline_count() != 0u || watchdog.latest_count() != 0u || watchdog.window_start().is_some()
            || watchdog.misses_in_window() != 0u) {
            ::fixy::report(::fixy::Sink::Err,
                           "the diagnostics of a watchdog with no source should be all "
                           "zero with no open window; got baseline={} latest={}\n",
                           static_cast<unsigned long long>(watchdog.baseline_count()),
                           static_cast<unsigned long long>(watchdog.latest_count()));
            ++failures;
        }
    }

    // A budget of zero turns the watchdog off outright.
    {
        Policy policy = Policy::none();
        policy.deadline_miss_budget = 0;
        DeadlineWatchdog watchdog = mint_deadline_watchdog(startup, /*senses=*/::fixy::none, policy);
        const auto v = watchdog.observe(runner);
        if (v != WatchdogVerdict::InsufficientData) {
            ::fixy::report(::fixy::Sink::Err, "budget=0 should disable watchdog; got {}\n", watchdog_verdict_name(v));
            ++failures;
        }
        if (watchdog.miss_budget() != 0u) {
            ::fixy::report(::fixy::Sink::Err, "budget getter returns {}; expected 0\n", watchdog.miss_budget());
            ++failures;
        }
    }

    // A window of zero turns it off too, independently of the budget.
    // Were it not disabled, every observation would see the window as
    // already elapsed and rebase itself, and the verdict would depend
    // on nothing but call timing.
    {
        Policy policy = Policy::production();
        policy.watchdog_window_sec = 0;
        DeadlineWatchdog watchdog = mint_deadline_watchdog(startup, /*senses=*/::fixy::none, policy);
        for (int i = 0; i < 5; ++i) {
            const auto v = watchdog.observe(runner);
            if (v != WatchdogVerdict::InsufficientData) {
                ::fixy::report(::fixy::Sink::Err,
                               "a zero window should disable the watchdog; "
                               "got {} on iteration {}\n",
                               watchdog_verdict_name(v), i);
                ++failures;
            }
        }
        if (watchdog.window_ns() != 0u) {
            ::fixy::report(::fixy::Sink::Err, "window_ns() = {}; expected 0 for window_sec=0\n",
                           static_cast<unsigned long long>(watchdog.window_ns()));
            ++failures;
        }
    }

    // Demotion walks down the real-time classes one step at a time
    // and stops at the floor.  The idle class is not a weaker
    // real-time class but a separate thing, so it stays put.
    if (demote_one_step(SchedClass::Deadline) != SchedClass::Fifo) {
        ::fixy::report(::fixy::Sink::Err, "demote(Deadline) wrong: expected Fifo\n");
        ++failures;
    }
    if (demote_one_step(SchedClass::Fifo) != SchedClass::Other) {
        ::fixy::report(::fixy::Sink::Err, "demote(Fifo) wrong: expected Other\n");
        ++failures;
    }
    if (demote_one_step(SchedClass::RoundRobin) != SchedClass::Other) {
        ::fixy::report(::fixy::Sink::Err, "demote(RoundRobin) wrong: expected Other\n");
        ++failures;
    }
    if (demote_one_step(SchedClass::Other) != SchedClass::Other) {
        ::fixy::report(::fixy::Sink::Err, "demote(Other) wrong: expected Other (already at floor)\n");
        ++failures;
    }
    if (demote_one_step(SchedClass::Batch) != SchedClass::Other) {
        ::fixy::report(::fixy::Sink::Err, "demote(Batch) wrong: expected Other (same-tier downshift)\n");
        ++failures;
    }
    if (demote_one_step(SchedClass::Idle) != SchedClass::Idle) {
        ::fixy::report(::fixy::Sink::Err, "demote(Idle) wrong: expected Idle (not an RT class)\n");
        ++failures;
    }

    {
        Policy policy = Policy::production();
        DeadlineWatchdog watchdog = mint_deadline_watchdog(startup, /*senses=*/::fixy::none, policy);
        if (watchdog.miss_budget() != policy.deadline_miss_budget) {
            ::fixy::report(::fixy::Sink::Err, "miss_budget() = {}; expected {}\n", watchdog.miss_budget(),
                           policy.deadline_miss_budget);
            ++failures;
        }
        const uint64_t expected_window_ns = static_cast<uint64_t>(policy.watchdog_window_sec) * 1000000000ull;
        if (watchdog.window_ns() != expected_window_ns) {
            ::fixy::report(::fixy::Sink::Err, "window_ns() = {}; expected {}\n",
                           static_cast<unsigned long long>(watchdog.window_ns()),
                           static_cast<unsigned long long>(expected_window_ns));
            ++failures;
        }
        if (watchdog.baseline_count() != 0u || watchdog.latest_count() != 0u || watchdog.window_start().is_some()
            || watchdog.misses_in_window() != 0u) {
            ::fixy::report(::fixy::Sink::Err, "fresh watchdog diagnostics not at zero\n");
            ++failures;
        }
    }

    // A reset returns the watchdog to the state it had before any
    // observation.
    {
        Policy policy = Policy::production();
        DeadlineWatchdog watchdog = mint_deadline_watchdog(startup, /*senses=*/::fixy::none, policy);
        (void)watchdog.observe(runner);  // no source, so no state changes
        watchdog.reset();
        if (watchdog.baseline_count() != 0u || watchdog.latest_count() != 0u || watchdog.window_start().is_some()) {
            ::fixy::report(::fixy::Sink::Err, "reset() should zero diagnostics\n");
            ++failures;
        }
    }

    // A failed read of the boot clock is no signal.  The result of a
    // failed read stands in for a clock that fails, because a working clock
    // cannot be made to fail here.  A failed read has no value, so no zero
    // or other value stands for it.
    {
        const ::fixy::Result<::fixy::BootClockBytes<uint64_t>, ::foundation::os::Errno> failed_read{
            ::fixy::err(::foundation::os::Errno::eio)};
        Policy policy = Policy::production();
        DeadlineWatchdog watchdog = mint_deadline_watchdog(startup, /*senses=*/::fixy::none, policy);
        if (watchdog.observe_at(runner, failed_read) != WatchdogVerdict::InsufficientData) {
            ::fixy::report(::fixy::Sink::Err, "a failed clock read must give InsufficientData\n");
            ++failures;
        }

        // With a scheduler source, a real reading opens the window and a
        // failed read changes nothing.  The source needs a BPF load, so a
        // process with the BPF capabilities must load it, and a process
        // without them skips this part.  The probe of the tracepoint reads
        // beneath the sys root of a set of the host roots.
        ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
        ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(startup, ::fixy::fs::RootPlan{});
        ::fixy::Box<::crucible::perf::Senses> senses = ::fixy::mint_box<::crucible::perf::Senses>(
            ::foundation::effects::testing::test().alloc,
            ::crucible::perf::Senses::load_subset(startup, roots.ref(),
                                                  ::crucible::perf::SensesMask{.sched_switch = true}));
        bool const has_no_counter = ::foundation::core::with_view(
            senses, [](::crucible::perf::Senses const& source) noexcept { return source.sched_switch().is_none(); });
        if (has_no_counter) {
            load_verdict = crucible::test::verdict_of_no_load("warden::DeadlineWatchdog with a sched_switch source");
        } else {
            // The watchdog takes the Senses, and the test reads them no more.
            DeadlineWatchdog sensing =
                mint_deadline_watchdog(startup, crucible::warden::WatchdogSource::some(std::move(senses)), policy);
            const auto boot_clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Boot>(runner);
            const auto reading = boot_clock.read(
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(runner));
            if (reading.is_err()) {
                ::fixy::report(::fixy::Sink::Err, "a read of the boot clock failed\n");
                ++failures;
            } else {
                (void)sensing.observe_at(runner, reading);
                const auto window_start = sensing.window_start();
                const uint64_t latest = sensing.latest_count();
                const bool is_opened_by_the_read = reading.match(
                    [&window_start](crucible::warden::BootReading const& stamp) {
                        return window_start == ::fixy::Option<crucible::warden::BootReading>::some(stamp);
                    },
                    [](::foundation::os::Errno const&) { return false; });
                if (!is_opened_by_the_read) {
                    ::fixy::report(::fixy::Sink::Err, "a real reading did not open the window\n");
                    ++failures;
                }
                if (sensing.observe_at(runner, failed_read) != WatchdogVerdict::InsufficientData
                    || !(sensing.window_start() == window_start) || sensing.latest_count() != latest) {
                    ::fixy::report(::fixy::Sink::Err, "a failed clock read changed the state of the watchdog\n");
                    ++failures;
                }
            }
        }
    }

    // A watchdog moved into a new home keeps working.
    {
        Policy policy = Policy::production();
        DeadlineWatchdog watchdog_src = mint_deadline_watchdog(startup, /*senses=*/::fixy::none, policy);
        DeadlineWatchdog watchdog_sink = std::move(watchdog_src);
        const auto v = watchdog_sink.observe(runner);
        if (v != WatchdogVerdict::InsufficientData) {
            ::fixy::report(::fixy::Sink::Err, "moved-into watchdog should still observe; got {}\n",
                           watchdog_verdict_name(v));
            ++failures;
        }
    }

    if (failures == 0) {
        ::fixy::check::pass(kTest, "warden::DeadlineWatchdog smoke OK\n");
    }
    return crucible::test::exit_code_of(failures, load_verdict);
}
