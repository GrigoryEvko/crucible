// Tests of the engine of a budgeted wait of foundation/os/WaitEngine.h.
//
// A predicate that holds ends the wait before any read of the counter and
// before any park.  The zero budget parks after one read of the predicate and
// no read of the counter.  A counter of the test that rises by small steps
// ends the spin once the spin ticks pass, and a step above the gap ends it
// at that read.  A budget with no sign reads no gap.  The budget of a stated
// time ends the spin at most one turn past that time, also when each read of the
// predicate is slow.  A time of zero parks at once, and a gap of 251
// microseconds ends the spin when one of 249 does not.  A park that gave up
// ends the wait with gave_up only when the predicate still does not hold.
// The back-off doubles its turns after each read that fails, up to the cap
// of its type.  A gap of a back-off counts one sign for its site, and a
// predicate that holds at once reads no counter.  A long back-off sleeps at each
// site that can sleep.  The counter of the test
// fakes each time, so no test reads a clock.

#include <foundation/os/WaitEngine.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Backoff.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WakeWord.h>

#include <cstdint>
#include <utility>

namespace {

using ::fixy::TestRunnerCtx;
namespace os = ::foundation::os;
using os::operator""_ms;
using os::operator""_ns;
using os::operator""_us;

// A counter of the test: each read adds the step, and the read at jump_at
// adds the jump in place of the step.
class TestCounter final {
public:
    constexpr TestCounter(std::uint64_t step, std::uint64_t jump_at, std::uint64_t jump) noexcept
        : step_{step}, jump_at_{jump_at}, jump_{jump} {}

    [[nodiscard]] std::uint64_t read() noexcept {
        ++reads_;
        value_ += reads_ == jump_at_ ? jump_ : step_;
        return value_;
    }

    [[nodiscard]] std::uint64_t reads() const noexcept { return reads_; }

private:
    std::uint64_t step_ = 0;
    std::uint64_t jump_at_ = 0;
    std::uint64_t jump_ = 0;
    std::uint64_t value_ = 0;
    std::uint64_t reads_ = 0;
};

// The record of one wait of the test: the calls of the predicate, the parks,
// and the call of the predicate from which it holds.
struct WaitRecord final {
    std::uint64_t calls = 0;
    std::uint64_t parks = 0;
    std::uint64_t holds_from = 0;
};

// A budget of 1000 spin ticks, 8 turns between two reads, and a gap in ticks,
// or no gap.
[[nodiscard]] os::WaitBudget budget_with_gap(std::uint64_t gap) noexcept {
    return os::WaitBudget::of(os::SpinCounterTicks{std::uint64_t{1000}}, os::SpinPauses{std::uint32_t{8}},
                              os::SpinCounterTicks{gap});
}

// The wait of the test: the predicate holds from its call holds_from, and
// each park makes the predicate hold.
[[nodiscard]] os::WaitOutcome wait_with(TestCounter& counter, os::WaitBudget const& budget,
                                        WaitRecord& record) noexcept {
    auto const holds = [&record]() noexcept {
        ++record.calls;
        return record.holds_from != 0 && record.calls >= record.holds_from;
    };
    auto const park = [&record]() noexcept {
        ++record.parks;
        record.holds_from = record.calls + 1;
        return os::ParkOutcome::woke;
    };
    return os::WaitEngine::spin_then_park_with_counter(counter, budget, holds, park);
}

void test_a_held_predicate_reads_no_counter(TestRunnerCtx const& test) {
    TestCounter counter{10, 0, 0};
    WaitRecord record{.holds_from = 1};
    CRUCIBLE_TEST_ASSERT(test, wait_with(counter, budget_with_gap(500), record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, counter.reads() == 0 && record.parks == 0 && record.calls == 1);
}

void test_the_zero_budget_parks_at_once(TestRunnerCtx const& test) {
    TestCounter counter{10, 0, 0};
    WaitRecord record{};
    CRUCIBLE_TEST_ASSERT(test, wait_with(counter, os::WaitBudget::zero(), record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, counter.reads() == 0 && record.parks == 1 && record.calls == 2);
}

// Steps of 100 ticks: the start read and ten more reach 1000 ticks, so the
// spin reads the counter 11 times and then parks.  A round of one turn takes more
// than an eighth of the gap, so each round has one turn.
void test_a_spin_ends_when_its_ticks_pass(TestRunnerCtx const& test) {
    TestCounter counter{100, 0, 0};
    WaitRecord record{};
    CRUCIBLE_TEST_ASSERT(test, wait_with(counter, budget_with_gap(500), record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, counter.reads() == 11 && record.parks == 1 && record.calls == 1 + 10 + 1);
}

// The third read jumps 600 ticks past the second, above the gap of 500, so
// the spin parks at that read.
void test_a_gap_parks_at_once(TestRunnerCtx const& test) {
    TestCounter counter{100, 3, 600};
    WaitRecord record{};
    CRUCIBLE_TEST_ASSERT(test, wait_with(counter, budget_with_gap(500), record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, counter.reads() == 3 && record.parks == 1);
}

// With no gap, the same jump is no sign: it brings the spin to its ticks at
// the sixth read.
void test_no_sign_reads_no_gap(TestRunnerCtx const& test) {
    TestCounter counter{100, 3, 600};
    WaitRecord record{};
    CRUCIBLE_TEST_ASSERT(test, wait_with(counter, budget_with_gap(0), record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, counter.reads() == 6 && record.parks == 1);
}

// The budget of a stated time at 1 GHz, so one tick of the counter of the test is
// one nanosecond.  Its check has 25 turns, the default of a host with no facts.
[[nodiscard]] os::WaitBudget stated_at_one_ghz(os::SpinTime time) noexcept {
    constexpr os::TickRate one_ghz =
        os::tick_rate_of(os::SpinCounterTicks{std::uint64_t{1000}}, os::WaitNanoseconds{std::uint64_t{1000}});
    return os::stated_budget_of(time, os::WaitFacts{}, one_ghz);
}

// Reads that are 1 microsecond apart: a spin of 100 microseconds parks at the read
// that shows them, 100 reads after its start.  The rounds grow from one turn to the
// 25 turns of the check.  Past the 250 turns of the dense part, each round has a
// quarter of them, 6 long turns.
void test_a_stated_time_ends_at_its_read(TestRunnerCtx const& test) {
    TestCounter counter{1000, 0, 0};
    WaitRecord record{};
    CRUCIBLE_TEST_ASSERT(test, wait_with(counter, stated_at_one_ghz(100_us), record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, counter.reads() == 101 && record.parks == 1);
    std::uint64_t const growing = 1 + 2 + 4 + 8 + 16;
    CRUCIBLE_TEST_ASSERT(test, record.calls == 1 + growing + 9 * 25 + 86 * 6 + 1);
}

// The ticks from the start of a spin of TIME to its park, when each call of the
// predicate takes TURN_TICKS and a read of the counter takes none.
[[nodiscard]] std::uint64_t ticks_of_a_spin(TestRunnerCtx const& test, os::SpinTime time,
                                            std::uint64_t turn_ticks) noexcept {
    std::uint64_t now = 0;
    std::uint64_t ticks_at_the_park = 0;
    struct SharedCounter final {
        std::uint64_t const& now;
        [[nodiscard]] std::uint64_t read() const noexcept { return now; }
    };
    SharedCounter counter{now};
    bool is_parked = false;
    auto const takes_its_ticks = [&now, &is_parked, turn_ticks]() noexcept {
        now += turn_ticks;
        return is_parked;
    };
    auto const park = [&now, &ticks_at_the_park, &is_parked]() noexcept {
        ticks_at_the_park = now;
        is_parked = true;
        return os::ParkOutcome::woke;
    };
    CRUCIBLE_TEST_ASSERT(
        test, os::WaitEngine::spin_then_park_with_counter(counter, stated_at_one_ghz(time), takes_its_ticks, park)
                  == os::WaitOutcome::held);
    // The first call of the predicate comes before the start of the spin.
    return ticks_at_the_park - turn_ticks;
}

// A spin takes at least its time and at most one turn more, for a turn of a pause
// and for turns of 1, 5 and 20 microseconds.  A time of one nanosecond is one turn.
void test_a_spin_takes_its_time_and_one_turn(TestRunnerCtx const& test) {
    for (std::uint64_t const turn_ticks : ::foundation::core::FixedArray<std::uint64_t, 4>{41, 1000, 5000, 20000}) {
        std::uint64_t const spun = ticks_of_a_spin(test, 10_us, turn_ticks);
        CRUCIBLE_TEST_ASSERT(test, spun >= 10000 && spun < 10000 + turn_ticks);
    }
    CRUCIBLE_TEST_ASSERT(test, ticks_of_a_spin(test, 1_ns, 41) == 41);
}

// A time of zero parks after one read of the predicate, with no read of the counter.
void test_a_stated_time_of_zero_parks_at_once(TestRunnerCtx const& test) {
    TestCounter counter{1000, 0, 0};
    WaitRecord record{};
    CRUCIBLE_TEST_ASSERT(test, wait_with(counter, stated_at_one_ghz(0_us), record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, counter.reads() == 0 && record.parks == 1 && record.calls == 2);
}

// Two reads 251 microseconds apart end a spin of 1 millisecond at the second one.
// Two reads 249 microseconds apart do not, and the spin still ends after its
// millisecond: 250 microseconds up to the third read, and 750 reads for the rest.
void test_the_gap_of_a_stated_time(TestRunnerCtx const& test) {
    os::WaitBudget const budget = stated_at_one_ghz(1_ms);
    TestCounter lost{1000, 3, 251000};
    WaitRecord record{};
    CRUCIBLE_TEST_ASSERT(test, wait_with(lost, budget, record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, lost.reads() == 3 && record.parks == 1);

    TestCounter stopped{1000, 3, 249000};
    record = WaitRecord{};
    CRUCIBLE_TEST_ASSERT(test, wait_with(stopped, budget, record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, stopped.reads() == 753 && record.parks == 1);
}

// A predicate that holds in the long part of the spin ends the wait with no park.
void test_a_predicate_ends_the_long_part(TestRunnerCtx const& test) {
    TestCounter counter{1000, 0, 0};
    WaitRecord record{.holds_from = 290};
    CRUCIBLE_TEST_ASSERT(test, wait_with(counter, stated_at_one_ghz(1_ms), record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, counter.reads() == 20 && record.parks == 0 && record.calls == record.holds_from);
}

// The predicate holds at its 20th call, in the round of 8 turns after the fifth
// read of the counter, so the wait parks no time.
void test_a_predicate_ends_the_spin_between_two_reads(TestRunnerCtx const& test) {
    TestCounter counter{100, 0, 0};
    WaitRecord record{.holds_from = 20};
    CRUCIBLE_TEST_ASSERT(test, wait_with(counter, budget_with_gap(0), record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, record.calls == 20 && counter.reads() == 5 && record.parks == 0);
}

// A park that wakes for nothing parks again.  A park that gives up ends the
// wait with gave_up when the predicate does not hold after it, and with held
// when it does.
void test_a_park_that_gives_up(TestRunnerCtx const& test) {
    TestCounter counter{10, 0, 0};
    std::uint64_t parks = 0;
    auto const never_holds = []() noexcept { return false; };
    auto const gives_up_third = [&parks]() noexcept {
        ++parks;
        return parks < 3 ? os::ParkOutcome::woke : os::ParkOutcome::gave_up;
    };
    os::WaitOutcome const gave_up =
        os::WaitEngine::spin_then_park_with_counter(counter, os::WaitBudget::zero(), never_holds, gives_up_third);
    CRUCIBLE_TEST_ASSERT(test, gave_up == os::WaitOutcome::gave_up && parks == 3);

    bool is_set = false;
    auto const is_set_now = [&is_set]() noexcept { return is_set; };
    auto const sets_and_gives_up = [&is_set]() noexcept {
        is_set = true;
        return os::ParkOutcome::gave_up;
    };
    os::WaitOutcome const held =
        os::WaitEngine::spin_then_park_with_counter(counter, os::WaitBudget::zero(), is_set_now, sets_and_gives_up);
    CRUCIBLE_TEST_ASSERT(test, held == os::WaitOutcome::held && counter.reads() == 0);
}

// The back-off reads a predicate that holds one time and keeps its turns.  A
// predicate that holds at its fifth call doubles the turns four times, from
// 1 to 16.  A predicate that holds at its tenth call brings the turns to the
// cap of 128, and the cap holds.  The state carries over to the next spin.
// The budget reads no sign and the site never sleeps, so no back-off reads the
// counter.
void test_the_back_off_doubles_to_its_cap(TestRunnerCtx const& test) {
    std::uint64_t calls = 0;
    std::uint64_t holds_at = 1;
    auto const holds_at_its_call = [&calls, &holds_at]() noexcept {
        ++calls;
        return calls == holds_at;
    };
    TestCounter counter{10, 0, 0};
    os::WaitBudget const no_sign = budget_with_gap(0);
    os::BackOffTurns backoff = os::BackOffTurns::first();
    os::WaitEngine::back_off_until_with_counter(counter, no_sign, os::SpinSite::spin_gate, backoff, holds_at_its_call);
    CRUCIBLE_TEST_ASSERT(test, calls == 1 && backoff.count().raw() == 1);

    calls = 0;
    holds_at = 5;
    os::WaitEngine::back_off_until_with_counter(counter, no_sign, os::SpinSite::spin_gate, backoff, holds_at_its_call);
    CRUCIBLE_TEST_ASSERT(test, calls == 5 && backoff.count().raw() == 16);

    calls = 0;
    holds_at = 10;
    os::WaitEngine::back_off_until_with_counter(counter, no_sign, os::SpinSite::spin_gate, backoff, holds_at_its_call);
    CRUCIBLE_TEST_ASSERT(test, calls == 10 && backoff.count().raw() == os::kMostBackOffTurns);
    CRUCIBLE_TEST_ASSERT(test, counter.reads() == 0);
}

// A back-off of a type with a cap of its own doubles up to that cap.
void test_a_back_off_keeps_the_cap_of_its_type(TestRunnerCtx const& test) {
    using WideTurns = ::foundation::core::Backoff<::foundation::core::unit::Count<os::BackOffTurnDomain>, 1, 1024>;
    std::uint64_t calls = 0;
    auto const holds_at_the_twelfth_call = [&calls]() noexcept { return ++calls == 12; };
    TestCounter counter{10, 0, 0};
    WideTurns backoff = WideTurns::first();
    os::WaitEngine::back_off_until_with_counter(counter, budget_with_gap(0), os::SpinSite::fork_sweep, backoff,
                                                holds_at_the_twelfth_call);
    CRUCIBLE_TEST_ASSERT(test, calls == 12 && backoff.count().raw() == 1024);
}

// The sign of a back-off.  A predicate that holds at its first call reads no
// counter and counts no sign.  A predicate that holds at its fifth call runs
// 1 + 2 + 4 + 8 turns, so the back-off reads the counter at its start and
// after the eighth turn.  A step of the counter above the gap at that second
// read counts one sign for the site, and steps below the gap count none.
void test_a_gap_of_a_back_off_counts_one_sign(TestRunnerCtx const& test) {
    ::foundation::core::Nondet const nondet =
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(test);
    os::SpinSigns const before = os::spin_signs_of(nondet, os::SpinSite::snapshot_read);
    os::SpinSigns const before_other = os::spin_signs_of(nondet, os::SpinSite::once_wait);

    std::uint64_t calls = 0;
    auto const holds_at_once = [&calls]() noexcept { return ++calls == 1; };
    TestCounter untouched{10, 0, 0};
    os::BackOffTurns backoff = os::BackOffTurns::first();
    os::WaitEngine::back_off_until_with_counter(untouched, budget_with_gap(500), os::SpinSite::snapshot_read, backoff,
                                                holds_at_once);
    CRUCIBLE_TEST_ASSERT(test, untouched.reads() == 0);

    calls = 0;
    auto const holds_at_the_fifth_call = [&calls]() noexcept { return ++calls == 5; };
    TestCounter jumps{10, 2, 5000};
    backoff = os::BackOffTurns::first();
    os::WaitEngine::back_off_until_with_counter(jumps, budget_with_gap(500), os::SpinSite::snapshot_read, backoff,
                                                holds_at_the_fifth_call);
    CRUCIBLE_TEST_ASSERT(test, calls == 5 && jumps.reads() == 2);

    calls = 0;
    TestCounter steps{10, 0, 0};
    backoff = os::BackOffTurns::first();
    os::WaitEngine::back_off_until_with_counter(steps, budget_with_gap(500), os::SpinSite::once_wait, backoff,
                                                holds_at_the_fifth_call);
    CRUCIBLE_TEST_ASSERT(test, calls == 5 && steps.reads() == 2);

    CRUCIBLE_TEST_ASSERT(test, os::spin_signs_of(nondet, os::SpinSite::snapshot_read).raw() == before.raw() + 1);
    CRUCIBLE_TEST_ASSERT(test, os::spin_signs_of(nondet, os::SpinSite::once_wait).raw() == before_other.raw());
}

// The answer of a thread for its outbox, which counts the sleeps that ask for it.
class CountsSleeps final {
public:
    explicit CountsSleeps(std::uint32_t& sleeps) noexcept : sleeps_{sleeps} {}

    [[nodiscard]] os::KeepsOutbox operator()() const noexcept {
        ++sleeps_;
        return os::KeepsOutbox{"this thread of the test freed nothing"};
    }

private:
    std::uint32_t& sleeps_;
};
constexpr auto kKeep = []() noexcept { return os::KeepsOutbox{"this thread of the test freed nothing"}; };

// The reads of the counter of one back-off whose predicate holds at the call holds_at.  The
// progress is none, or the calls of the predicate divided by calls_of_a_step.  The sleeps are
// the calls of the answer for the outbox.
[[nodiscard]] std::uint64_t count_reads_of_a_back_off(TestCounter counter, std::uint64_t holds_at) noexcept {
    std::uint64_t calls = 0;
    auto const holds = [&calls, holds_at]() noexcept { return ++calls == holds_at; };
    os::BackOffTurns backoff = os::BackOffTurns::first();
    os::WaitEngine::back_off_until_with_counter(counter, budget_with_gap(500), os::SpinSite::spin_gate, backoff, holds);
    return counter.reads();
}
struct LongBackOff final {
    std::uint64_t reads = 0;
    std::uint32_t sleeps = 0;
};
[[nodiscard]] LongBackOff run_beside_a_progress(TestCounter counter, std::uint64_t holds_at,
                                                std::uint64_t calls_of_a_step) noexcept {
    std::uint64_t calls = 0;
    std::uint32_t sleeps = 0;
    auto const holds = [&calls, holds_at]() noexcept { return ++calls == holds_at; };
    auto const progress = [&calls, calls_of_a_step]() noexcept { return calls / calls_of_a_step; };
    CountsSleeps const before_sleep{sleeps};
    os::BackOffTurns backoff = os::BackOffTurns::first();
    os::WaitEngine::back_off_until_with_counter(counter, budget_with_gap(500), os::SpinSite::locked_claim, backoff,
                                                holds, progress, before_sleep);
    return LongBackOff{.reads = counter.reads(), .sleeps = sleeps};
}
[[nodiscard]] std::uint64_t count_reads_beside_a_progress(TestCounter counter, std::uint64_t holds_at,
                                                          std::uint64_t calls_of_a_step) noexcept {
    return run_beside_a_progress(counter, holds_at, calls_of_a_step).reads;
}

// A back-off whose progress stands still takes one sleep after its spin, and then it spins
// again from one turn on.  A read adds 10 ticks after each 8 turns, so the 1000 ticks of
// the spin pass in the thirteenth round, after 895 turns and 112 reads.  The sleep makes no
// turn, so the next read is the one that starts the new spin.  A lost core ends the spin at
// the second read.  A back-off with no progress goes on with its turns for the whole wait.
void test_a_long_back_off_sleeps(TestRunnerCtx const& test) {
    TestCounter const steps{10, 0, 0};
    TestCounter const loses_the_core{10, 2, 5000};
    constexpr std::uint64_t kStandsStill = 1000;
    constexpr std::uint64_t kLook = os::kLastLookTurns;
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(steps, 14, kStandsStill) == 112);
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(steps, 14 + kLook, kStandsStill) == 112);
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(steps, 15 + kLook, kStandsStill) == 113);
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(steps, 2 * (14 + kLook), kStandsStill) == 2 * 112);
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(steps, 2 * (14 + kLook) + 1, kStandsStill) == 2 * 112 + 1);
    // The sign comes in the fourth round, so the last look starts with the sixth call, and
    // the first call after it reads the predicate after the sleep.
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(loses_the_core, 5 + kLook, kStandsStill) == 2);
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(loses_the_core, 6 + kLook, kStandsStill) == 3);
    // Each sleep asks for the answer one time, and a wait that ends in its last look sleeps
    // one time less.
    CRUCIBLE_TEST_ASSERT(test, run_beside_a_progress(steps, 14 + kLook, kStandsStill).sleeps == 0);
    CRUCIBLE_TEST_ASSERT(test, run_beside_a_progress(steps, 15 + kLook, kStandsStill).sleeps == 1);
    CRUCIBLE_TEST_ASSERT(test, run_beside_a_progress(steps, 2 * (14 + kLook), kStandsStill).sleeps == 1);
    CRUCIBLE_TEST_ASSERT(test, run_beside_a_progress(steps, 2 * (14 + kLook) + 1, kStandsStill).sleeps == 2);
    // The back-off reads the counter after 1023 turns in the first line, and after 31 turns
    // in the second one.
    CRUCIBLE_TEST_ASSERT(test, count_reads_of_a_back_off(steps, 15) == 128);
    CRUCIBLE_TEST_ASSERT(test, count_reads_of_a_back_off(loses_the_core, 6) == 4);
}

// A back-off whose progress changes in the last look does not sleep, also after a sign.  The
// time of its spin starts again.
void test_a_back_off_stays_awake_beside_a_progress(TestRunnerCtx const& test) {
    TestCounter const steps{10, 0, 0};
    TestCounter const loses_the_core{10, 2, 5000};
    // The first turn of the last look is the call 15, and it changes the progress.  Each later
    // round has 128 turns and 16 reads.  The spin takes 1000 ticks, so seven rounds stand
    // between two looks.  The calls 15 and 23 are the ones of the looks.
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(steps, 15, 1) == 112);
    for (std::uint64_t round = 1; round <= 7; ++round) {
        CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(steps, 15 + round, 1) == 112 + 16 * round);
    }
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(steps, 23, 1) == 112 + 16 * 7);
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(steps, 24, 1) == 112 + 16 * 8);
    // A progress that changes at the last turn of the look also keeps the wait awake, and one
    // that changes after it comes too late.
    constexpr std::uint64_t kLook = os::kLastLookTurns;
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(steps, 15 + kLook, 14 + kLook) == 112 + 16);
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(steps, 15 + kLook, 15 + kLook) == 113);
    // After a sign in the fourth round, the call 6 is the one of the look.
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(loses_the_core, 6, 1) == 2);
    CRUCIBLE_TEST_ASSERT(test, count_reads_beside_a_progress(loses_the_core, 7, 1) == 4);
}

// A predicate of a class that holds a View by value and has a const call.
struct HoldsTwoNumbers {
    ::foundation::core::View<int const> numbers{};
    bool operator()() const noexcept { return numbers.size() == 2; }
};

// A predicate of a class with two calls.  The const call counts itself and holds
// from the call holds_at on.  The other call counts itself apart and holds at once.
// The gate of a wait judges the call that the object of the caller runs, so a wait
// on a const object runs the const call in each turn, also through a copy.
class CountsEachCall final {
public:
    CountsEachCall(std::uint64_t& const_calls, std::uint64_t& other_calls, std::uint64_t holds_at) noexcept
        : const_calls_{const_calls}, other_calls_{other_calls}, holds_at_{holds_at} {}

    [[nodiscard]] bool operator()() const noexcept { return ++const_calls_ >= holds_at_; }
    [[nodiscard]] bool operator()() noexcept {
        ++other_calls_;
        return true;
    }

private:
    std::uint64_t& const_calls_;
    std::uint64_t& other_calls_;
    std::uint64_t holds_at_ = 0;
};

// Each turn of a back-off and of a claim runs the const call of a const object.
// A copy that is not const runs the other call, which no gate judged.
void test_a_back_off_keeps_the_const_of_its_bodies(TestRunnerCtx const& test) {
    std::uint64_t reads = 0;
    std::uint64_t claims = 0;
    std::uint64_t other_calls = 0;
    CountsEachCall const is_free{reads, other_calls, 5};
    os::BackOffTurns backoff = os::BackOffTurns::first();
    os::WaitEngine::back_off_until(os::SpinSite::locked_claim, backoff, is_free);
    CRUCIBLE_TEST_ASSERT(test, reads == 5 && other_calls == 0);

    // The read of is_free fails four times, and then each read holds.  The claim
    // takes the lock at its third call.
    reads = 0;
    CountsEachCall const try_claim{claims, other_calls, 3};
    os::WaitEngine::claim_with_back_off(os::SpinSite::locked_claim, try_claim, is_free);
    CRUCIBLE_TEST_ASSERT(test, claims == 3 && reads == 6 && other_calls == 0);
}

// A claim that takes the lock at once reads is_free never.  A claim that
// fails twice backs off on is_free between two claims, and ends at the third
// claim.
void test_a_claim_with_a_back_off(TestRunnerCtx const& test) {
    std::uint64_t claims = 0;
    std::uint64_t reads = 0;
    std::uint64_t takes_at = 1;
    auto const try_claim = [&claims, &takes_at]() noexcept { return ++claims >= takes_at; };
    auto const is_free = [&reads]() noexcept {
        ++reads;
        return true;
    };
    os::WaitEngine::claim_with_back_off(os::SpinSite::locked_claim, try_claim, is_free);
    CRUCIBLE_TEST_ASSERT(test, claims == 1 && reads == 0);

    claims = 0;
    takes_at = 3;
    os::WaitEngine::claim_with_back_off(os::SpinSite::locked_claim, try_claim, is_free);
    CRUCIBLE_TEST_ASSERT(test, claims == 3 && reads == 2);

    // A const functor that holds a View passes the gate of the claim, and the
    // cold path takes its own copy of it.
    ::foundation::core::FixedArray<int, 2> const numbers{1, 2};
    HoldsTwoNumbers const holds_two{numbers.view()};
    claims = 0;
    os::WaitEngine::claim_with_back_off(os::SpinSite::locked_claim, try_claim, holds_two);
    CRUCIBLE_TEST_ASSERT(test, claims == 3);
}

// The back-off with the counter of the core and the budget of the process
// returns at a predicate that holds.
void test_the_core_counter_back_off(TestRunnerCtx const& test) {
    std::uint64_t calls = 0;
    auto const holds_at_the_ninth_call = [&calls]() noexcept { return ++calls == 9; };
    os::BackOffTurns backoff = os::BackOffTurns::first();
    os::WaitEngine::back_off_until(os::SpinSite::locked_claim, backoff, holds_at_the_ninth_call);
    CRUCIBLE_TEST_ASSERT(test, calls == 9 && backoff.count().raw() == os::kMostBackOffTurns);
}

// The wait with the counter of the core ends with held at a predicate that
// holds, and parks at the zero budget.
void test_the_core_counter_wait(TestRunnerCtx const& test) {
    std::uint64_t parks = 0;
    bool is_set = false;
    auto const always_holds = []() noexcept { return true; };
    auto const counts_a_park = [&parks]() noexcept {
        ++parks;
        return os::ParkOutcome::woke;
    };
    CRUCIBLE_TEST_ASSERT(test, os::WaitEngine::spin_then_park(budget_with_gap(500), always_holds, counts_a_park)
                                   == os::WaitOutcome::held);
    auto const is_set_now = [&is_set]() noexcept { return is_set; };
    auto const sets_in_a_park = [&parks, &is_set]() noexcept {
        ++parks;
        is_set = true;
        return os::ParkOutcome::woke;
    };
    CRUCIBLE_TEST_ASSERT(test, os::WaitEngine::spin_then_park(os::WaitBudget::zero(), is_set_now, sets_in_a_park)
                                   == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, parks == 1);
}

// The object that the lent wait gives to each call: the reads of the
// predicate, the parks, and the flag that a park sets.
struct LentTurns {
    std::uint64_t reads = 0;
    std::uint64_t parks = 0;
    bool is_set = false;
};

// The lent wait gives the object of the caller to each call of the predicate
// and of the park.  At the zero budget it reads the predicate, parks once,
// and reads the predicate again, and a predicate that holds at once parks
// never.
void test_the_lent_wait(TestRunnerCtx const& test) {
    auto const reads_the_flag = [](LentTurns& turns) noexcept {
        ++turns.reads;
        return turns.is_set;
    };
    auto const sets_in_a_park = [](LentTurns& turns) noexcept {
        ++turns.parks;
        turns.is_set = true;
        return os::ParkOutcome::woke;
    };
    LentTurns parked{};
    CRUCIBLE_TEST_ASSERT(
        test, os::WaitEngine::spin_then_park_lent(os::WaitBudget::zero(), parked, reads_the_flag, sets_in_a_park)
                  == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, parked.reads == 2 && parked.parks == 1);
    LentTurns held{.reads = 0, .parks = 0, .is_set = true};
    CRUCIBLE_TEST_ASSERT(test,
                         os::WaitEngine::spin_then_park_lent(budget_with_gap(500), held, reads_the_flag, sets_in_a_park)
                             == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, held.reads == 1 && held.parks == 0);
}

// A doze spins for kDozeSpin, and a turn counts no pause and asks for no answer.  Then each
// step asks for the answer for the outbox and sleeps.  The sleep stands for the pauses of its
// time: 50 microseconds first, and twice the time up to one millisecond.
void test_a_doze_spins_and_then_sleeps(TestRunnerCtx const& test) {
    std::uint32_t answers = 0;
    CountsSleeps const before_sleep{answers};
    os::Doze doze{};
    os::SpinPauses step = doze.step(before_sleep);
    CRUCIBLE_TEST_ASSERT(test, doze.count_sleeps() == 0);
    while (doze.count_sleeps() == 0) {
        CRUCIBLE_TEST_ASSERT(test, step.raw() == 0 && answers == 0);
        step = doze.step(before_sleep);
    }
    std::uint32_t microseconds = 50;
    for (std::uint32_t sleeps = 1; sleeps <= 7; ++sleeps) {
        CRUCIBLE_TEST_ASSERT(test, doze.count_sleeps() == sleeps && answers == sleeps);
        CRUCIBLE_TEST_ASSERT(test, step.raw() == microseconds * 1000 / os::kDozePauseNanos);
        microseconds = ::foundation::core::min(2 * microseconds, os::kLongestDoze.microseconds());
        step = doze.step(before_sleep);
    }
    // A new wait spins again.
    os::Doze next{};
    answers = 0;
    CRUCIBLE_TEST_ASSERT(test, next.step(before_sleep).raw() == 0 && next.count_sleeps() == 0 && answers == 0);
}

// A doze on a word marks the word after its spin, and makes the pauses of about one
// microsecond (check_pauses of the budget) before its first nap.  A notifier that takes the mark there calls no kernel, and the waiter
// marks the word again before it naps.  After a nap that its time ended, a notifier calls the
// kernel one time.  After the wait, a notifier finds no mark.
void test_a_doze_on_a_word_naps_after_its_mark(TestRunnerCtx const& test) {
    os::NapWord const word{};
    word.notify();
    CRUCIBLE_TEST_ASSERT(test, word.count_wakes() == 0);
    std::uint32_t answers = 0;
    CountsSleeps const before_sleep{answers};
    os::Doze doze{};
    while (!word.is_marked()) {
        CRUCIBLE_TEST_ASSERT(test, doze.step_on(word, before_sleep).raw() == 0 && doze.count_sleeps() == 0);
    }
    word.notify();
    CRUCIBLE_TEST_ASSERT(test, word.count_wakes() == 0 && !word.is_marked());
    // A notifier can also take the mark right before the nap, and then no nap begins.
    CRUCIBLE_TEST_ASSERT(test, word.nap(os::Nap::longest()) == os::NapEnd::refused && word.count_naps() == 0);
    // The pauses before the nap ask for no answer, and the nap asks for one.
    CRUCIBLE_TEST_ASSERT(test, answers == 0);
    std::uint32_t pauses = 0;
    while (doze.count_sleeps() == 0) {
        static_cast<void>(doze.step_on(word, before_sleep));
        ++pauses;
    }
    CRUCIBLE_TEST_ASSERT(test, answers == 1);
    // The rest of the pauses after the first mark, those after the second one, and the nap.
    std::uint32_t const check = os::doze_budget_of_process(test.cap().nondet).check_pauses().raw();
    CRUCIBLE_TEST_ASSERT(test, pauses == 2 * check);
    CRUCIBLE_TEST_ASSERT(test, word.count_naps() == 1 && word.is_marked());
    // The next nap needs no new mark.
    CRUCIBLE_TEST_ASSERT(test, word.nap(os::Nap::of_microseconds(1)) == os::NapEnd::time_passed);
    CRUCIBLE_TEST_ASSERT(test, word.count_naps() == 2);
    word.notify();
    CRUCIBLE_TEST_ASSERT(test, word.count_wakes() == 1 && !word.is_marked());
    word.mark();
    word.unmark();
    word.notify();
    CRUCIBLE_TEST_ASSERT(test, word.count_wakes() == 1);
}

// The guess of a consumer whose causes came late in each of the waits.
[[nodiscard]] os::WaitGuess guess_after_late_waits(int waits) noexcept {
    os::WaitGuess guess{};
    for (int wait = 0; wait < waits; ++wait)
        guess = guess.after(os::CauseCame::after_the_spin);
    return guess;
}

// The first step of a doze on a word with a late guess marks the word, and the first step on
// another word is a turn of the spin.  A wait that ends in its spin counts as early.  The
// first nap of a wait with no spin takes the time of the spin, and the second one takes a
// millisecond, so a wait with both naps counts as late.  A wait with no step changes nothing.
void test_a_doze_learns_when_its_cause_comes(TestRunnerCtx const& test) {
    os::NapWord const word{};
    os::Doze spins{};
    static_cast<void>(spins.step_on(word, kKeep));
    CRUCIBLE_TEST_ASSERT(test, !word.is_marked());
    spins.end_on(word);
    CRUCIBLE_TEST_ASSERT(test, word.guess() == os::WaitGuess{});

    os::WaitGuess const some_late = guess_after_late_waits(5);
    word.keep_guess(some_late);
    os::Doze ends_in_its_spin{};
    static_cast<void>(ends_in_its_spin.step_on(word, kKeep));
    ends_in_its_spin.end_on(word);
    CRUCIBLE_TEST_ASSERT(test, word.guess() == some_late.after(os::CauseCame::inside_the_spin));

    os::WaitGuess const all_late = guess_after_late_waits(20);
    word.keep_guess(all_late);
    os::Doze{}.end_on(word);
    CRUCIBLE_TEST_ASSERT(test, word.guess() == all_late);
    os::Doze naps_at_once{};
    static_cast<void>(naps_at_once.step_on(word, kKeep));
    CRUCIBLE_TEST_ASSERT(test, word.is_marked());
    auto const takes_the_nap = [&word, &naps_at_once](os::Nap nap) noexcept {
        std::uint32_t const sleeps = naps_at_once.count_sleeps();
        std::uint32_t pauses = 0;
        while (naps_at_once.count_sleeps() == sleeps) {
            pauses = naps_at_once.step_on(word, kKeep).raw();
        }
        return pauses == nap.microseconds() * 1000 / os::kDozePauseNanos;
    };
    CRUCIBLE_TEST_ASSERT(test, takes_the_nap(os::kNapForSpin));
    CRUCIBLE_TEST_ASSERT(test, takes_the_nap(os::kLongestDoze));
    naps_at_once.end_on(word);
    CRUCIBLE_TEST_ASSERT(test, !word.is_marked());
    CRUCIBLE_TEST_ASSERT(test, word.guess() == all_late.after(os::CauseCame::after_the_spin));
}

// Gives the wakes that the notify of another thread paid for one waiter, at most one.
[[nodiscard]] std::uint32_t count_wakes_of_one_wait(TestRunnerCtx const& test) {
    os::NapWord const word{};
    ::foundation::core::Atomic<std::uint32_t> value{0};
    auto waiter = [&word, &value]() noexcept {
        os::Doze doze{};
        while (value.load_acquire() == 0) {
            static_cast<void>(doze.step_on(word, kKeep));
        }
        doze.end_on(word);
    };
    auto notifier = [&word, &value]() noexcept {
        while (word.count_naps() == 0) {
            CRUCIBLE_SPIN_PAUSE;
        }
        value.store_release(1);
        word.notify();
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, test, "a waiter and its notifier share one word on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(waiter), std::move(notifier))
        .expect("the host starts the two threads of the test");
    CRUCIBLE_TEST_ASSERT(test, word.count_wakes() <= 1 && !word.is_marked());
    return word.count_wakes();
}

// The notify of another thread wakes a waiter that naps.  A notifier that loses its core
// between its store and its notify can come after the end of the wait, and then it finds no
// mark and makes no call.  So the test asks for one wake in some rounds, and not in each one.
void test_a_notify_ends_a_nap(TestRunnerCtx const& test) {
    constexpr std::uint32_t kMostRounds = 100;
    std::uint32_t wakes = 0;
    for (std::uint32_t round = 0; round < kMostRounds && wakes == 0; ++round)
        wakes = count_wakes_of_one_wait(test);
    CRUCIBLE_TEST_ASSERT(test, wakes == 1);
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_a_held_predicate_reads_no_counter(test);
    test_the_zero_budget_parks_at_once(test);
    test_a_spin_ends_when_its_ticks_pass(test);
    test_a_gap_parks_at_once(test);
    test_no_sign_reads_no_gap(test);
    test_a_stated_time_ends_at_its_read(test);
    test_a_spin_takes_its_time_and_one_turn(test);
    test_a_stated_time_of_zero_parks_at_once(test);
    test_the_gap_of_a_stated_time(test);
    test_a_predicate_ends_the_long_part(test);
    test_a_predicate_ends_the_spin_between_two_reads(test);
    test_a_park_that_gives_up(test);
    test_the_back_off_doubles_to_its_cap(test);
    test_a_back_off_keeps_the_cap_of_its_type(test);
    test_a_gap_of_a_back_off_counts_one_sign(test);
    test_a_long_back_off_sleeps(test);
    test_a_back_off_stays_awake_beside_a_progress(test);
    test_the_core_counter_back_off(test);
    test_a_claim_with_a_back_off(test);
    test_a_back_off_keeps_the_const_of_its_bodies(test);
    test_the_core_counter_wait(test);
    test_the_lent_wait(test);
    test_a_doze_spins_and_then_sleeps(test);
    test_a_doze_on_a_word_naps_after_its_mark(test);
    test_a_doze_learns_when_its_cause_comes(test);
    test_a_notify_ends_a_nap(test);
    ::fixy::check::pass(test, "test_os_wait_engine: all PASSED\n");
    return 0;
}
