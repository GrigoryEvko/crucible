// Tests of the engine of a budgeted wait of foundation/os/WaitEngine.h.
//
// A predicate that holds ends the wait before any read of the counter and
// before any park.  The zero budget parks after one read of the predicate and
// no read of the counter.  A counter of the test that rises by small steps
// ends the spin once the spin ticks pass, and a step above the gap ends it
// at that read.  A budget with no sign reads no gap.  A park that gave up
// ends the wait with gave_up only when the predicate still does not hold.
// The back-off doubles its turns after each read that fails, up to its cap.
// The counter of the test fakes each time, so no test reads a clock.

#include <foundation/os/WaitEngine.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/os/WaitBudget.h>

#include <cstdint>

namespace {

using ::fixy::TestRunnerCtx;
namespace os = ::foundation::os;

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
// spin reads the counter 11 times and then parks.
void test_a_spin_ends_when_its_ticks_pass(TestRunnerCtx const& test) {
    TestCounter counter{100, 0, 0};
    WaitRecord record{};
    CRUCIBLE_TEST_ASSERT(test, wait_with(counter, budget_with_gap(500), record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, counter.reads() == 11 && record.parks == 1 && record.calls == 1 + 10 * 8 + 1);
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

// The predicate holds at its 20th call, between the third and the fourth
// read of the counter, so the wait parks no time.
void test_a_predicate_ends_the_spin_between_two_reads(TestRunnerCtx const& test) {
    TestCounter counter{100, 0, 0};
    WaitRecord record{.holds_from = 20};
    CRUCIBLE_TEST_ASSERT(test, wait_with(counter, budget_with_gap(500), record) == os::WaitOutcome::held);
    CRUCIBLE_TEST_ASSERT(test, record.calls == 20 && counter.reads() == 3 && record.parks == 0);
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
void test_the_back_off_doubles_to_its_cap(TestRunnerCtx const& test) {
    std::uint64_t calls = 0;
    std::uint64_t holds_at = 1;
    auto const holds_at_its_call = [&calls, &holds_at]() noexcept {
        ++calls;
        return calls == holds_at;
    };
    os::BackOffTurns backoff = os::BackOffTurns::first();
    os::WaitEngine::back_off_until(backoff, holds_at_its_call);
    CRUCIBLE_TEST_ASSERT(test, calls == 1 && backoff.count().raw() == 1);

    calls = 0;
    holds_at = 5;
    os::WaitEngine::back_off_until(backoff, holds_at_its_call);
    CRUCIBLE_TEST_ASSERT(test, calls == 5 && backoff.count().raw() == 16);

    calls = 0;
    holds_at = 10;
    os::WaitEngine::back_off_until(backoff, holds_at_its_call);
    CRUCIBLE_TEST_ASSERT(test, calls == 10 && backoff.count().raw() == os::kMostBackOffTurns);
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

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_a_held_predicate_reads_no_counter(test);
    test_the_zero_budget_parks_at_once(test);
    test_a_spin_ends_when_its_ticks_pass(test);
    test_a_gap_parks_at_once(test);
    test_no_sign_reads_no_gap(test);
    test_a_predicate_ends_the_spin_between_two_reads(test);
    test_a_park_that_gives_up(test);
    test_the_back_off_doubles_to_its_cap(test);
    test_the_core_counter_wait(test);
    test_the_lent_wait(test);
    ::fixy::check::pass(test, "test_os_wait_engine: all PASSED\n");
    return 0;
}
