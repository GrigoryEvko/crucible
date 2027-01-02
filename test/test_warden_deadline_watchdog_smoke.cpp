// The deadline watchdog and the log of its verdicts, with no capability and no program in
// the kernel.  test_warden_preemption_counter.cpp has the tests of its counter.
//
// A verdict needs a known count, so the test plants it: a PreemptionWindow gets each look
// from the test, and a whole watchdog reads a planted folder (watchdog_rig.h).  A watchdog
// of a thread that ended and one of a host with no /proc read the real folder.  The clock
// moves on its own, so no case waits for a window of a policy.  A window of one nanosecond is
// over at the next reading, and a window of one hour is never over.  An oracle judges
// judge_span.

#include <crucible/warden/DeadlineWatchdog.h>
#include <crucible/warden/Policy.h>
#include <crucible/warden/PreemptionCounter.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>

#include "watchdog_rig.h"

#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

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
[[nodiscard]] ::fixy::ColdInitCtx grant_startup() noexcept {
    return ::fixy::ColdInitCtx{::foundation::effects::testing::init()};
}
const ::fixy::TestRunnerCtx runner{::foundation::effects::testing::test()};

static_assert(static_cast<int>(WatchdogVerdict::NoData) == 0,
              "NoData must be the zero value, so a default verdict says that no count came");
static_assert(static_cast<int>(WatchdogVerdict::InsufficientData) == 1);
static_assert(static_cast<int>(WatchdogVerdict::Healthy) == 2);
static_assert(static_cast<int>(WatchdogVerdict::Downgrade) == 3);
static_assert(sizeof(WatchdogVerdict) == 1, "WatchdogVerdict packs into one byte (uint8_t underlying)");

static_assert(!std::is_copy_constructible_v<DeadlineWatchdog>,
              "DeadlineWatchdog rolling-window state must not be copied; "
              "copying would shadow a stale window over a new one");
static_assert(!std::is_copy_assignable_v<DeadlineWatchdog>, "see copy-ctor rationale");
static_assert(std::is_move_constructible_v<DeadlineWatchdog>,
              "A watchdog must be movable into the state struct that owns it.");
static_assert(std::is_move_assignable_v<DeadlineWatchdog>, "see move-ctor rationale");
static_assert(sizeof(DeadlineWatchdog) <= 128, "One background thread uses a watchdog, from a Box: two cache lines");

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

// The verdict that holds for each span of inner cells to outer cells, or InsufficientData
// when two of them differ.  The time of a count lies between its two clocks, so each of
// these spans can be the one between the counts.
[[nodiscard]] WatchdogVerdict judge_each_span(::fixy::FixedList<WatchdogVerdict, kMostCells> const& of_cells,
                                              std::uint64_t inner, std::uint64_t outer) noexcept {
    WatchdogVerdict const first = *of_cells.view().get(inner - 1).expect("the span has at most the most cells");
    for (std::uint64_t cells = inner; cells <= outer; ++cells) {
        if (*of_cells.view().get(cells - 1).expect("the span has at most the most cells") != first)
            return WatchdogVerdict::InsufficientData;
    }
    return first;
}

// The number of spans for which judge_span and the oracle give two verdicts.
[[nodiscard]] int count_verdicts_against_oracle() noexcept {
    using Span = crucible::warden::BootReading::span_type;
    int failures = 0;
    for (std::uint64_t window = 1; window <= kMostWindow; ++window) {
        for (std::uint64_t budget = 1; budget <= kMostBudget; ++budget) {
            for (std::uint64_t misses = 0; misses <= kMostMisses; ++misses) {
                ::fixy::FixedList<WatchdogVerdict, kMostCells> of_cells{};
                for (std::uint64_t cells = 1; cells <= kMostCells; ++cells)
                    CRUCIBLE_TEST_ASSERT(kTest,
                                         of_cells.append(judge_each_placement(misses, cells, budget, window)).is_ok());
                for (std::uint64_t inner = 1; inner <= kMostCells; ++inner) {
                    for (std::uint64_t outer = inner; outer <= kMostCells; ++outer) {
                        WatchdogVerdict const judged = crucible::warden::judge_span(
                            crucible::warden::ObservedSpan{
                                .misses = misses, .inner = Span{inner}, .outer = Span{outer}},
                            crucible::warden::MissLimit{.budget = budget, .window = Span{window}});
                        WatchdogVerdict const expected = judge_each_span(of_cells, inner, outer);
                        if (judged == expected) continue;
                        ::fixy::report(::fixy::Sink::Err,
                                       "{} misses in {} to {} units with {} for each {} units: judge_span gives {}, "
                                       "and the placements give {}\n",
                                       misses, inner, outer, budget, window, watchdog_verdict_name(judged),
                                       watchdog_verdict_name(expected));
                        ++failures;
                    }
                }
            }
        }
    }
    return failures;
}

using crucible::test::PlantedThreadCounts;
using crucible::test::claim_of;
using crucible::test::id_of_an_ended_thread;
using crucible::test::open_counter;
using crucible::test::open_planted;
using crucible::test::this_recording_thread;
using crucible::warden::BootReading;
using crucible::warden::ClockResult;
using crucible::warden::CountedPreemptions;
using crucible::warden::CountResult;
using crucible::warden::FirstCount;
using crucible::warden::MissLimit;
using crucible::warden::NextCount;
using crucible::warden::NoPreemptionCount;
using crucible::warden::PreemptionCount;
using crucible::warden::PreemptionCounter;
using crucible::warden::PreemptionWindow;
using crucible::warden::RecordingClaim;
using crucible::warden::RecordingClaimCell;
using crucible::warden::RecordingThread;
using crucible::warden::ThreadLook;
using crucible::warden::TimedVerdict;
using crucible::warden::VerdictLog;

// A reading of the boot clock.
[[nodiscard]] BootReading read_boot_clock() noexcept {
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Boot>(runner);
    return clock.read(::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(runner))
        .expect("the host gives the boot clock");
}

// A reading of the boot clock that is later than earlier.
[[nodiscard]] BootReading read_after(BootReading const& earlier) noexcept {
    BootReading later = read_boot_clock();
    while (later == earlier)
        later = read_boot_clock();
    return later;
}

// A look at a thread between before and after.
[[nodiscard]] ThreadLook look_at(BootReading const& before, CountedPreemptions const& counted,
                                 BootReading const& after) noexcept {
    return ThreadLook{.before = ClockResult{before}, .counted = CountResult{counted}, .after = ClockResult{after}};
}

// True when no window is open, as at the start of a watchdog.
[[nodiscard]] bool has_no_window(PreemptionWindow const& window) noexcept {
    return window.start().is_none() && window.baseline() == PreemptionCount{0};
}

void test_names_each_verdict() {
    CRUCIBLE_TEST_ASSERT(kTest, watchdog_verdict_name(WatchdogVerdict::NoData) == "NoData");
    CRUCIBLE_TEST_ASSERT(kTest, watchdog_verdict_name(WatchdogVerdict::InsufficientData) == "InsufficientData");
    CRUCIBLE_TEST_ASSERT(kTest, watchdog_verdict_name(WatchdogVerdict::Healthy) == "Healthy");
    CRUCIBLE_TEST_ASSERT(kTest, watchdog_verdict_name(WatchdogVerdict::Downgrade) == "Downgrade");
    ::fixy::check::pass(kTest, "  test_names_each_verdict: PASSED\n");
}

// A verdict and its time go through one word, for each verdict.  The age is the time
// from the observation, and a verdict of no observation has none.
void test_a_verdict_keeps_its_time() {
    BootReading const observed = read_boot_clock();
    for (WatchdogVerdict const verdict :
         ::fixy::FixedArray<WatchdogVerdict, 4>{WatchdogVerdict::NoData, WatchdogVerdict::InsufficientData,
                                                WatchdogVerdict::Healthy, WatchdogVerdict::Downgrade}) {
        TimedVerdict const timed{verdict, observed};
        CRUCIBLE_TEST_ASSERT(kTest, timed.verdict_when_observed() == verdict && timed.is_observed());
        CRUCIBLE_TEST_ASSERT(kTest, timed.age_at(observed) == ::fixy::some(BootReading::span_type{0}));
        BootReading const later = read_boot_clock();
        CRUCIBLE_TEST_ASSERT(kTest, timed.age_at(later) == later.elapsed_since(observed));

        // A later reader sees the verdict up to the age that it believes, and NoData after
        // it.  A reading before the observation gives NoData too.
        BootReading::span_type const age = later.elapsed_since(observed).expect("later is not before the observation");
        CRUCIBLE_TEST_ASSERT(kTest, timed.verdict_at(later, age) == verdict);
        if (age != BootReading::span_type{0}) {
            BootReading::span_type const shorter{age.raw() - 1};
            CRUCIBLE_TEST_ASSERT(kTest, timed.verdict_at(later, shorter) == WatchdogVerdict::NoData);
            BootReading::span_type const longest{::fixy::max_of<std::uint64_t>};
            CRUCIBLE_TEST_ASSERT(kTest,
                                 TimedVerdict(verdict, later).verdict_at(observed, longest) == WatchdogVerdict::NoData);
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, TimedVerdict{}.verdict_when_observed() == WatchdogVerdict::NoData
                                    && !TimedVerdict{}.is_observed());
    CRUCIBLE_TEST_ASSERT(kTest, TimedVerdict{}.age_at(observed).is_none());
    ::fixy::check::pass(kTest, "  test_a_verdict_keeps_its_time: PASSED\n");
}

// The limits of the planted looks: ten misses, in a window that is over at the next reading
// or in one that is never over.
constexpr std::uint64_t kBudget = 10;
constexpr MissLimit kShort{.budget = kBudget, .window = BootReading::span_type{1}};
constexpr MissLimit kLong{.budget = kBudget, .window = BootReading::span_type{3600000000000}};

[[nodiscard]] CountedPreemptions first_count(std::uint64_t count) noexcept {
    return CountedPreemptions{FirstCount{PreemptionCount{count}}};
}
[[nodiscard]] CountedPreemptions next_count(std::uint64_t count) noexcept {
    return CountedPreemptions{NextCount{PreemptionCount{count}}};
}

// The judge gets the misses, the budget and the window of the limit: a count over the
// budget is a Downgrade in a window that is not over, one within it proves nothing there,
// and one within it is Healthy when the window is over.  The time of a verdict is the clock
// before its count.
void test_a_window_judges_its_counts() {
    BootReading const start = read_boot_clock();
    BootReading const opened = read_after(start);
    PreemptionWindow running{kLong};
    CRUCIBLE_TEST_ASSERT(kTest, running.judge(look_at(start, first_count(100), opened))
                                    == TimedVerdict(WatchdogVerdict::InsufficientData, start));
    BootReading const later = read_after(opened);
    CRUCIBLE_TEST_ASSERT(kTest, running.judge(look_at(later, next_count(100 + kBudget), later))
                                    == TimedVerdict(WatchdogVerdict::InsufficientData, later));
    CRUCIBLE_TEST_ASSERT(kTest, running.judge(look_at(later, next_count(101 + kBudget), later))
                                    == TimedVerdict(WatchdogVerdict::Downgrade, later));
    CRUCIBLE_TEST_ASSERT(kTest, running.start() == ::fixy::some(opened) && "a window that runs keeps its start");

    PreemptionWindow over{kShort};
    static_cast<void>(over.judge(look_at(start, first_count(100), opened)));
    BootReading const next = read_after(later);
    CRUCIBLE_TEST_ASSERT(kTest, over.judge(look_at(later, next_count(100 + kBudget), next))
                                    == TimedVerdict(WatchdogVerdict::Healthy, later));
    ::fixy::check::pass(kTest, "  test_a_window_judges_its_counts: PASSED\n");
}

// A window that is over gives its place to the next one.  The next one starts at the clock
// after the count, with that count as its baseline, so it holds no miss of the last one.
void test_a_window_rolls() {
    BootReading const start = read_boot_clock();
    BootReading const opened = read_after(start);
    BootReading const before = read_after(opened);
    BootReading const after = read_after(before);
    PreemptionWindow window{kShort};
    static_cast<void>(window.judge(look_at(start, first_count(100), opened)));
    CRUCIBLE_TEST_ASSERT(kTest, window.start() == ::fixy::some(opened) && "a window starts after its first count");
    static_cast<void>(window.judge(look_at(before, next_count(100 + kBudget), after)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         window.start() == ::fixy::some(after) && window.baseline() == PreemptionCount{100 + kBudget});
    // The next window holds its own misses alone, and these are within the budget.
    BootReading const next = read_after(after);
    CRUCIBLE_TEST_ASSERT(kTest, window.judge(look_at(next, next_count(100 + 2 * kBudget), next))
                                    == TimedVerdict(WatchdogVerdict::Healthy, next));
    ::fixy::check::pass(kTest, "  test_a_window_rolls: PASSED\n");
}

// The clocks of two looks give four spans between them.  Healthy needs a whole window in
// the shortest one, and Downgrade needs the misses over the budget in the longest one.  So
// a window as long as any of the three others proves nothing.
void test_a_verdict_takes_its_own_clocks() {
    BootReading const before_first = read_boot_clock();
    BootReading const after_first = read_after(before_first);
    BootReading const before_last = read_after(after_first);
    BootReading const after_last = read_after(before_last);
    auto const verdict_of = [&](BootReading const& from, BootReading const& to, std::uint64_t misses) noexcept {
        PreemptionWindow window{
            MissLimit{.budget = kBudget, .window = to.elapsed_since(from).expect("the readings rise")}};
        static_cast<void>(window.judge(look_at(before_first, first_count(100), after_first)));
        return window.judge(look_at(before_last, next_count(100 + misses), after_last)).verdict_when_observed();
    };
    constexpr WatchdogVerdict kNothing = WatchdogVerdict::InsufficientData;
    CRUCIBLE_TEST_ASSERT(kTest, verdict_of(after_first, before_last, kBudget) == WatchdogVerdict::Healthy);
    CRUCIBLE_TEST_ASSERT(kTest, verdict_of(after_first, after_last, kBudget) == kNothing);
    CRUCIBLE_TEST_ASSERT(kTest, verdict_of(before_first, before_last, kBudget) == kNothing);
    CRUCIBLE_TEST_ASSERT(kTest, verdict_of(before_first, after_last, kBudget) == kNothing);

    CRUCIBLE_TEST_ASSERT(kTest, verdict_of(before_first, after_last, kBudget + 1) == WatchdogVerdict::Downgrade);
    CRUCIBLE_TEST_ASSERT(kTest, verdict_of(before_first, before_last, kBudget + 1) == kNothing);
    CRUCIBLE_TEST_ASSERT(kTest, verdict_of(after_first, after_last, kBudget + 1) == kNothing);
    CRUCIBLE_TEST_ASSERT(kTest, verdict_of(after_first, before_last, kBudget + 1) == kNothing);
    ::fixy::check::pass(kTest, "  test_a_verdict_takes_its_own_clocks: PASSED\n");
}

// A look reads the clock, the count and the clock again, and each part goes to its place.
// The count is the one of the claim.  A release or a new claim during the count takes the
// count away.
void test_a_look_reads_in_its_order() {
    enum class Meanwhile : std::uint8_t {
        nothing,
        release,
        new_claim,
    };
    BootReading const first = read_boot_clock();
    BootReading const second = read_after(first);
    for (Meanwhile const meanwhile :
         ::fixy::FixedArray<Meanwhile, 3>{Meanwhile::nothing, Meanwhile::release, Meanwhile::new_claim}) {
        RecordingClaimCell recorder{};
        recorder.take(RecordingThread{700});
        ::fixy::FixedText<8> calls{};
        auto const note = [&calls](char call) noexcept { CRUCIBLE_TEST_ASSERT(kTest, calls.append(call).is_ok()); };
        std::uint32_t clock_reads = 0;
        ThreadLook look = crucible::warden::take_look(
            recorder,
            [&]() noexcept {
                note('t');
                return ClockResult{clock_reads++ == 0 ? first : second};
            },
            [&](RecordingClaim read) noexcept {
                note('c');
                CRUCIBLE_TEST_ASSERT(kTest, read == claim_of(RecordingThread{700}));
                if (meanwhile != Meanwhile::nothing) recorder.release();
                if (meanwhile == Meanwhile::new_claim) recorder.take(RecordingThread{700});
                return CountResult{first_count(7)};
            });
        CRUCIBLE_TEST_ASSERT(kTest, calls.view() == "tct");
        CRUCIBLE_TEST_ASSERT(kTest, std::move(look.before).ok() == ::fixy::some(first)
                                        && std::move(look.after).ok() == ::fixy::some(second));
        CRUCIBLE_TEST_ASSERT(kTest, look.counted.is_ok() == (meanwhile == Meanwhile::nothing));
        if (meanwhile != Meanwhile::nothing) {
            CRUCIBLE_TEST_ASSERT(kTest,
                                 std::move(look.counted).err() == ::fixy::some(NoPreemptionCount::claim_changed));
        }
    }
    ::fixy::check::pass(kTest, "  test_a_look_reads_in_its_order: PASSED\n");
}

// A first count opens a window, whatever window runs.  A read with no count closes it.  A
// look that a caller kept gives no span.
void test_what_ends_a_window() {
    BootReading const start = read_boot_clock();
    BootReading const opened = read_after(start);
    BootReading const later = read_after(opened);
    PreemptionWindow window{kLong};
    static_cast<void>(window.judge(look_at(start, first_count(0), opened)));
    CRUCIBLE_TEST_ASSERT(kTest, window.judge(look_at(later, first_count(1000), later))
                                    == TimedVerdict(WatchdogVerdict::InsufficientData, later));
    CRUCIBLE_TEST_ASSERT(kTest, window.start() == ::fixy::some(later) && window.baseline() == PreemptionCount{1000});

    CRUCIBLE_TEST_ASSERT(kTest, window.judge(look_at(opened, next_count(2000), opened))
                                    == TimedVerdict(WatchdogVerdict::InsufficientData, opened));
    CRUCIBLE_TEST_ASSERT(kTest, window.start() == ::fixy::some(later));

    CountResult const ended{::fixy::err(NoPreemptionCount::thread_ended)};
    CRUCIBLE_TEST_ASSERT(
        kTest, window.judge(ThreadLook{.before = ClockResult{later}, .counted = ended, .after = ClockResult{later}})
                   == TimedVerdict(WatchdogVerdict::NoData, later));
    CRUCIBLE_TEST_ASSERT(kTest, has_no_window(window));
    CRUCIBLE_TEST_ASSERT(kTest, window.judge(look_at(later, next_count(3000), later)).verdict_when_observed()
                                        == WatchdogVerdict::InsufficientData
                                    && window.start() == ::fixy::some(later));
    ::fixy::check::pass(kTest, "  test_what_ends_a_window: PASSED\n");
}

// A failed clock joins no two claims, and it takes no window from its own claim.  Each bad
// look has a failed clock before its count or after it, or a clock that goes back.  With a
// first count or with no count, it ends the window.  With the next count of the claim, the
// window goes on, and the next good look judges all of it.
void test_a_failed_clock_keeps_only_the_window_of_its_claim() {
    BootReading const opened = read_after(read_boot_clock());
    BootReading const later = read_after(opened);
    BootReading const last = read_after(later);
    MissLimit const limit{.budget = kBudget, .window = last.elapsed_since(opened).expect("the readings rise")};
    ClockResult const failed{::fixy::err(::foundation::os::Errno::eio)};
    // The window opens at 0 misses.  The bad look comes within the budget of that count, and
    // then far over it.
    for (std::uint64_t const count : ::fixy::FixedArray<std::uint64_t, 2>{kBudget, 1000}) {
        WatchdogVerdict const of_window = count == kBudget ? WatchdogVerdict::Healthy : WatchdogVerdict::Downgrade;
        auto const judge_after = [&](CountResult const& counted, bool goes_on) noexcept {
            ::fixy::FixedArray<ThreadLook, 3> const bad_looks{
                ThreadLook{.before = failed, .counted = counted, .after = ClockResult{later}},
                ThreadLook{.before = ClockResult{later}, .counted = counted, .after = failed},
                ThreadLook{.before = ClockResult{later}, .counted = counted, .after = ClockResult{opened}}};
            for (ThreadLook const& look : bad_looks) {
                PreemptionWindow window{limit};
                static_cast<void>(window.judge(look_at(opened, first_count(0), opened)));
                CRUCIBLE_TEST_ASSERT(kTest, window.judge(look) == TimedVerdict{} && has_no_window(window) != goes_on);
                CRUCIBLE_TEST_ASSERT(kTest, window.judge(look_at(last, next_count(count), last)).verdict_when_observed()
                                                == (goes_on ? of_window : WatchdogVerdict::InsufficientData));
            }
        };
        judge_after(CountResult{first_count(count)}, false);
        judge_after(CountResult{::fixy::err(NoPreemptionCount::claim_changed)}, false);
        judge_after(CountResult{next_count(count)}, true);
    }
    ::fixy::check::pass(kTest, "  test_a_failed_clock_keeps_only_the_window_of_its_claim: PASSED\n");
}

constexpr std::uint64_t kPace = 1000;

// The time from start to end in nanoseconds, and the windows of kPace that cover it.
[[nodiscard]] std::uint64_t time_between(BootReading const& start, BootReading const& end) noexcept {
    return end.elapsed_since(start).expect("the readings rise").raw();
}
[[nodiscard]] std::uint64_t windows_between(BootReading const& start, BootReading const& end) noexcept {
    return ::fixy::div_ceil(time_between(start, end), kPace);
}

// The first reading after earlier for which is_right is true.
template <class IsRight>
[[nodiscard]] BootReading read_until(BootReading const& earlier, IsRight const& is_right) noexcept {
    BootReading later = read_after(earlier);
    while (!is_right(later))
        later = read_after(later);
    return later;
}

// Two looks end a window each, with the most misses that prove nothing in the time of each
// one.  The two times together need one window less, so the second look gives a Downgrade.
// It tells these misses one time.  A quiet time before the first look, with one miss over
// one budget in more than five windows, does not hide the Downgrade.
void test_a_stretch_goes_on_over_a_window() {
    for (bool const is_quiet_before : ::fixy::FixedArray<bool, 2>{false, true}) {
        PreemptionWindow window{MissLimit{.budget = kBudget, .window = BootReading::span_type{kPace}}};
        BootReading start = read_boot_clock();
        std::uint64_t count = 0;
        static_cast<void>(window.judge(look_at(start, first_count(count), start)));
        if (is_quiet_before) {
            start = read_until(start, [&](BootReading const& at) { return time_between(start, at) > 5 * kPace; });
            count = kBudget + 1;
            CRUCIBLE_TEST_ASSERT(kTest, window.judge(look_at(start, next_count(count), start))
                                            == TimedVerdict(WatchdogVerdict::InsufficientData, start));
        }
        // The first time ends in the first half of a window, so the second one can end in the
        // same window.
        BootReading const middle = read_until(start, [&](BootReading const& at) {
            std::uint64_t const part = time_between(start, at) % kPace;
            return time_between(start, at) > kPace && part != 0 && part <= kPace / 2;
        });
        BootReading const end = read_until(middle, [&](BootReading const& at) {
            return windows_between(start, at) < windows_between(start, middle) + windows_between(middle, at);
        });
        count += kBudget * windows_between(start, middle);
        CRUCIBLE_TEST_ASSERT(kTest, window.judge(look_at(middle, next_count(count), middle))
                                        == TimedVerdict(WatchdogVerdict::InsufficientData, middle));
        count += kBudget * windows_between(middle, end);
        ThreadLook const last = look_at(end, next_count(count), end);
        CRUCIBLE_TEST_ASSERT(kTest, window.judge(last) == TimedVerdict(WatchdogVerdict::Downgrade, end));
        CRUCIBLE_TEST_ASSERT(kTest, window.judge(last).verdict_when_observed() != WatchdogVerdict::Downgrade);
    }
    ::fixy::check::pass(kTest, "  test_a_stretch_goes_on_over_a_window: PASSED\n");
}

// A burst of two budgets lies across the end of a window, with one budget on each side.  The
// window that ends is Healthy, and the next look gives the Downgrade of the burst.
void test_a_burst_across_two_windows_is_a_downgrade() {
    BootReading const start = read_boot_clock();
    BootReading quiet = read_after(start);
    BootReading middle = read_after(quiet);
    BootReading end = read_after(middle);
    // The burst from quiet to end is no longer than the window from start to middle.
    while (time_between(quiet, end) > time_between(start, middle)) {
        quiet = read_after(end);
        middle = read_after(quiet);
        end = read_after(middle);
    }
    PreemptionWindow window{
        MissLimit{.budget = kBudget, .window = middle.elapsed_since(start).expect("the readings rise")}};
    static_cast<void>(window.judge(look_at(start, first_count(0), start)));
    static_cast<void>(window.judge(look_at(quiet, next_count(0), quiet)));
    CRUCIBLE_TEST_ASSERT(kTest, window.judge(look_at(middle, next_count(kBudget), middle))
                                    == TimedVerdict(WatchdogVerdict::Healthy, middle));
    CRUCIBLE_TEST_ASSERT(kTest, window.judge(look_at(end, next_count(2 * kBudget), end))
                                    == TimedVerdict(WatchdogVerdict::Downgrade, end));
    ::fixy::check::pass(kTest, "  test_a_burst_across_two_windows_is_a_downgrade: PASSED\n");
}

// Each observation counts under its own verdict and under no other one.
void test_the_log_counts_each_verdict() {
    constexpr ::fixy::FixedArray<WatchdogVerdict, 4> kVerdicts{WatchdogVerdict::NoData,
                                                               WatchdogVerdict::InsufficientData,
                                                               WatchdogVerdict::Healthy, WatchdogVerdict::Downgrade};
    BootReading const observed = read_boot_clock();
    VerdictLog log{};
    CRUCIBLE_TEST_ASSERT(kTest, log.last() == TimedVerdict{});
    std::uint32_t turns = 0;
    for (WatchdogVerdict const verdict : kVerdicts) {
        ++turns;
        for (std::uint32_t turn = 0; turn < turns; ++turn)
            log.add(TimedVerdict{verdict, observed});
        CRUCIBLE_TEST_ASSERT(kTest, log.last() == TimedVerdict(verdict, observed));
        std::uint32_t expected = 0;
        for (WatchdogVerdict const other : kVerdicts) {
            ++expected;
            CRUCIBLE_TEST_ASSERT(kTest, log.count_of(other) == (expected <= turns ? expected : 0U));
        }
    }
    ::fixy::check::pass(kTest, "  test_the_log_counts_each_verdict: PASSED\n");
}

// No claim, no /proc and an ended recorder give NoData, with the time of the
// observation.  A policy with no budget or no window observes nothing.
void test_no_count_is_no_data() {
    RecordingClaimCell nobody{};
    RecordingClaimCell self{};
    self.take(this_recording_thread());
    RecordingClaimCell gone{};
    gone.take(id_of_an_ended_thread());
    Policy const policy = Policy::production();

    DeadlineWatchdog idle = mint_deadline_watchdog(grant_startup(), open_counter(), policy);
    TimedVerdict const no_recorder = idle.observe(runner, nobody);
    CRUCIBLE_TEST_ASSERT(kTest,
                         no_recorder.verdict_when_observed() == WatchdogVerdict::NoData && no_recorder.is_observed());
    CRUCIBLE_TEST_ASSERT(kTest, has_no_window(idle.window()));

    TimedVerdict const ended = idle.observe(runner, gone);
    CRUCIBLE_TEST_ASSERT(kTest, ended.verdict_when_observed() == WatchdogVerdict::NoData && ended.is_observed());

    DeadlineWatchdog blind = mint_deadline_watchdog(grant_startup(), PreemptionCounter{}, policy);
    for (int turn = 0; turn < 5; ++turn) {
        CRUCIBLE_TEST_ASSERT(kTest, blind.observe(runner, self).verdict_when_observed() == WatchdogVerdict::NoData);
    }
    CRUCIBLE_TEST_ASSERT(kTest, has_no_window(blind.window()));

    Policy no_budget = policy;
    no_budget.deadline_miss_budget = 0;
    Policy no_window = policy;
    no_window.watchdog_window_sec = 0;
    for (Policy const& off : ::fixy::FixedArray<Policy, 2>{no_budget, no_window}) {
        DeadlineWatchdog watchdog = mint_deadline_watchdog(grant_startup(), open_counter(), off);
        CRUCIBLE_TEST_ASSERT(kTest, watchdog.observe(runner, self) == TimedVerdict{});
        CRUCIBLE_TEST_ASSERT(kTest, has_no_window(watchdog.window()));
    }
    ::fixy::check::pass(kTest, "  test_no_count_is_no_data: PASSED\n");
}

// A whole watchdog over planted counts.  The count reaches the verdict: 1,000 preemptions
// inside one claim are over the budget of the policy.  1,000 preemptions between two claims
// of one thread are no work of a recorder, so the second claim opens a window and gives no
// verdict on them.  A claim of a different thread between the two changes nothing.
void test_a_claim_opens_a_window() {
    RecordingThread const thread{700};
    RecordingThread const other{701};
    for (bool const is_taken_between : ::fixy::FixedArray<bool, 2>{false, true}) {
        RecordingClaimCell recorder{};
        recorder.take(thread);
        PlantedThreadCounts const planted{};
        DeadlineWatchdog watchdog =
            mint_deadline_watchdog(grant_startup(), open_planted(planted), Policy::production());
        planted.plant(thread, 0);
        CRUCIBLE_TEST_ASSERT(kTest, watchdog.observe(runner, recorder).verdict_when_observed()
                                        == WatchdogVerdict::InsufficientData);
        ::fixy::Option<BootReading> const opened = watchdog.window().start();
        CRUCIBLE_TEST_ASSERT(kTest, opened.is_some());
        planted.plant(thread, 1000);
        CRUCIBLE_TEST_ASSERT(kTest,
                             watchdog.observe(runner, recorder).verdict_when_observed() == WatchdogVerdict::Downgrade);
        CRUCIBLE_TEST_ASSERT(kTest, watchdog.window().start() == opened);

        // After the release, no count of the thread is the count of a recorder.
        recorder.release();
        planted.plant(thread, 1500);
        CRUCIBLE_TEST_ASSERT(kTest,
                             watchdog.observe(runner, recorder).verdict_when_observed() == WatchdogVerdict::NoData);
        CRUCIBLE_TEST_ASSERT(kTest, has_no_window(watchdog.window()));

        if (is_taken_between) {
            recorder.take(other);
            recorder.release();
        }
        recorder.take(thread);
        planted.plant(thread, 2000);
        CRUCIBLE_TEST_ASSERT(kTest, watchdog.observe(runner, recorder).verdict_when_observed()
                                        == WatchdogVerdict::InsufficientData);
        CRUCIBLE_TEST_ASSERT(kTest, watchdog.window().start().is_some() && watchdog.window().start() != opened
                                        && watchdog.window().baseline() == PreemptionCount{2000});

        watchdog.reset();
        CRUCIBLE_TEST_ASSERT(kTest, has_no_window(watchdog.window()));
    }
    ::fixy::check::pass(kTest, "  test_a_claim_opens_a_window: PASSED\n");
}

// Demotion walks down the real-time classes one step at a time and stops at the
// floor.  The idle class is not a weaker real-time class but a separate thing, so it
// stays put.
void test_demotes_one_step() {
    CRUCIBLE_TEST_ASSERT(kTest, demote_one_step(SchedClass::Deadline) == SchedClass::Fifo);
    CRUCIBLE_TEST_ASSERT(kTest, demote_one_step(SchedClass::Fifo) == SchedClass::Other);
    CRUCIBLE_TEST_ASSERT(kTest, demote_one_step(SchedClass::RoundRobin) == SchedClass::Other);
    CRUCIBLE_TEST_ASSERT(kTest, demote_one_step(SchedClass::Other) == SchedClass::Other);
    CRUCIBLE_TEST_ASSERT(kTest, demote_one_step(SchedClass::Batch) == SchedClass::Other);
    CRUCIBLE_TEST_ASSERT(kTest, demote_one_step(SchedClass::Idle) == SchedClass::Idle);
    ::fixy::check::pass(kTest, "  test_demotes_one_step: PASSED\n");
}

void test_takes_the_policy() {
    Policy const policy = Policy::production();
    DeadlineWatchdog const watchdog = mint_deadline_watchdog(grant_startup(), PreemptionCounter{}, policy);
    MissLimit const limit = watchdog.window().limit();
    CRUCIBLE_TEST_ASSERT(kTest, limit.budget == policy.deadline_miss_budget);
    CRUCIBLE_TEST_ASSERT(kTest, limit.window.raw() == std::uint64_t{policy.watchdog_window_sec} * 1000000000);
    CRUCIBLE_TEST_ASSERT(kTest, has_no_window(watchdog.window()));
    ::fixy::check::pass(kTest, "  test_takes_the_policy: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_warden_deadline_watchdog_smoke:\n");
    test_names_each_verdict();
    test_a_verdict_keeps_its_time();
    // A verdict claims only what holds for each placement of the counted
    // preemptions in the observed time.
    CRUCIBLE_TEST_ASSERT(kTest, count_verdicts_against_oracle() == 0);
    test_a_window_judges_its_counts();
    test_a_window_rolls();
    test_a_verdict_takes_its_own_clocks();
    test_a_look_reads_in_its_order();
    test_what_ends_a_window();
    test_a_failed_clock_keeps_only_the_window_of_its_claim();
    test_a_stretch_goes_on_over_a_window();
    test_a_burst_across_two_windows_is_a_downgrade();
    test_the_log_counts_each_verdict();
    test_no_count_is_no_data();
    test_a_claim_opens_a_window();
    test_demotes_one_step();
    test_takes_the_policy();
    ::fixy::check::pass(kTest, "warden::DeadlineWatchdog smoke OK\n");
    return 0;
}
