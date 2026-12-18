// Tests of the lock of foundation/Locked.h.
//
// A free lock gives the result of the body from each door, and zero turns
// are one try.  While one thread holds the lock, with_turns of a second
// thread gives no value after its turns, with no hang, and try_with gives no
// value at once.  Eight threads that add through with, and eight that add
// through with_turns, give a sum that counts each body that ran.  A thread
// that takes a lock that it holds ends the process, in a child.

#include <foundation/Locked.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

using ::fixy::TestRunnerCtx;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;

using Count = ::foundation::Locked<std::uint64_t>;

// The context of a spin: the row of the test context narrowed to Test and
// Div.
[[nodiscard]] auto spin_ctx() noexcept {
    return TestRunnerCtx{eff::testing::test()}.in_row<eff::Row<eff::Effect::Test, eff::Effect::Div>>();
}

void test_a_free_lock_runs_each_body(TestRunnerCtx const& test) {
    Count count{};
    auto const add = [](std::uint64_t& value) noexcept { return ++value; };
    CRUCIBLE_TEST_ASSERT(test,
                         count.try_with(add).is_some_and([](std::uint64_t value) noexcept { return value == 1; }));
    CRUCIBLE_TEST_ASSERT(test, count.with_turns(::foundation::SpinTurns{0U}, add).is_some());
    CRUCIBLE_TEST_ASSERT(test, count.with(spin_ctx(), add) == 3);
    count.with(spin_ctx(), [](std::uint64_t& value) noexcept { value += 4; });
    CRUCIBLE_TEST_ASSERT(test, count.with(spin_ctx(), [](std::uint64_t& value) noexcept { return value; }) == 7);
}

// One thread holds the lock until the second thread gave up.  The second
// thread waits for the hold, and then its with_turns runs out of turns and
// its try_with fails.  The wait of the holder ends when the second thread
// gave up, so no thread waits with no bound.
void test_a_held_lock_runs_out_the_turns(TestRunnerCtx const& test) {
    Count count{};
    core::Atomic<std::uint32_t> is_held{0U};
    core::Atomic<std::uint32_t> has_given_up{0U};
    core::Atomic<std::uint32_t> was_refused{0U};
    auto holder = [&count, &is_held, &has_given_up] noexcept {
        count.with(spin_ctx(), [&is_held, &has_given_up](std::uint64_t& value) noexcept {
            is_held.store_release(1U);
            while (has_given_up.load_acquire() == 0U) {
                CRUCIBLE_SPIN_PAUSE;
            }
            ++value;
        });
    };
    auto waiter = [&count, &is_held, &has_given_up, &was_refused] noexcept {
        while (is_held.load_acquire() == 0U) {
            CRUCIBLE_SPIN_PAUSE;
        }
        auto const add = [](std::uint64_t& value) noexcept { return ++value; };
        bool const are_turns_out = count.with_turns(::foundation::SpinTurns{4096U}, add).is_none();
        bool const is_try_refused = count.try_with(add).is_none();
        was_refused.store_release(are_turns_out && is_try_refused ? 1U : 0U);
        has_given_up.store_release(1U);
    };
    ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{eff::testing::bg()}, test,
                                         "the lock under test and its flags are the state of the run",
                                         ::fixy::thread::ThreadOptions{}, std::move(holder), std::move(waiter))
        .expect("the thread door starts the holder and the waiter");
    CRUCIBLE_TEST_ASSERT(test, was_refused.load_acquire() == 1U);
    CRUCIBLE_TEST_ASSERT(test, count.try_with([](std::uint64_t& value) noexcept { return value; })
                                   .is_some_and([](std::uint64_t value) noexcept { return value == 1; }));
}

constexpr std::uint64_t kAddsOfEachThread = 20000;

// The adds of one thread through with: each body runs.
[[nodiscard]] auto adder(Count& count) noexcept {
    return [&count] noexcept {
        for (std::uint64_t round = 0; round < kAddsOfEachThread; ++round) {
            count.with(spin_ctx(), [](std::uint64_t& value) noexcept { ++value; });
        }
    };
}

// The adds of one thread through with_turns: the thread counts each body that
// ran.
[[nodiscard]] auto counted_adder(Count& count, core::Tally& ran) noexcept {
    return [&count, &ran] noexcept {
        for (std::uint64_t round = 0; round < kAddsOfEachThread; ++round) {
            if (count.with_turns(::foundation::SpinTurns{64U}, [](std::uint64_t& value) noexcept { ++value; })
                    .is_some()) {
                ran.add(1U);
            }
        }
    };
}

void test_sixteen_threads_add_under_the_lock(TestRunnerCtx const& test) {
    Count count{};
    core::Tally ran{};
    ::fixy::thread::run_joined_raw_probe(
        ::fixy::BgLoadCtx{eff::testing::bg()}, test, "the lock under test and its count are the state of the run",
        ::fixy::thread::ThreadOptions{}, adder(count), adder(count), adder(count), adder(count), adder(count),
        adder(count), adder(count), adder(count), counted_adder(count, ran), counted_adder(count, ran),
        counted_adder(count, ran), counted_adder(count, ran), counted_adder(count, ran), counted_adder(count, ran),
        counted_adder(count, ran), counted_adder(count, ran))
        .expect("the thread door starts the sixteen adders");
    std::uint64_t const sum = count.with(spin_ctx(), [](std::uint64_t& value) noexcept { return value; });
    CRUCIBLE_TEST_ASSERT(test, sum == 8 * kAddsOfEachThread + ran.read());
}

// A take of the lock in the body of its own holder ends the child.
[[gnu::noipa]] void take_a_held_lock() noexcept {
    Count count{};
    count.with(spin_ctx(), [&count](std::uint64_t& value) noexcept {
        value = count.try_with([](std::uint64_t& inner) noexcept { return inner; }).value_or(std::uint64_t{0});
    });
}

void test_a_take_by_the_holder_ends_the_child(TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(
            ::fixy::process::spawn_child(test, [] noexcept { take_a_held_lock(); }).expect("the test starts a child"))
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(test, !report.is_exit_with(0));
}

}  // namespace

int main() {
    TestRunnerCtx const test{eff::testing::test()};
    test_a_free_lock_runs_each_body(test);
    test_a_held_lock_runs_out_the_turns(test);
    test_sixteen_threads_add_under_the_lock(test);
    test_a_take_by_the_holder_ends_the_child(test);
    ::fixy::check::pass(test, "test_locked: all PASSED\n");
    return 0;
}
