// Tests of the lock of foundation/Locked.h.
//
// A free lock gives the result of the body from each door, and zero turns
// are one try.  While one thread holds the lock, with_turns of a second
// thread gives no value after its turns, with no hang, and try_with gives no
// value at once.  Two threads that add through with, and two that add
// through with_turns, give a sum that counts each body that ran.  A thread
// that takes a lock that it holds ends the process, in a child.  A fork while
// a second thread writes in its section waits for the section through the
// fork hooks of the lock, and the child sees a whole value and takes the
// lock.  The wait of that hook keeps the open envelopes of its thread.

#include <foundation/Locked.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/os/Fork.h>

#include <cstdint>
#include <utility>

namespace {

using ::fixy::TestRunnerCtx;
using ::foundation::heap::RawHeap;
namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace os = ::foundation::os;

using Count = ::foundation::Locked<std::uint64_t>;

// The context of a wait for the lock: the row of the test context narrowed to Test,
// Alloc and Div.
[[nodiscard]] auto spin_ctx() noexcept {
    return TestRunnerCtx{eff::testing::test()}
        .in_row<eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::Div>>();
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

// Four threads contend: two add through with, and two through with_turns.  A
// spin-only wait with more spinners than free cores ends only at the edges
// of a slice of the scheduler, so its count of instructions follows the load
// of the host.  Four spinners fit each host of the tests.  The same hazard in
// product code, a waiter on a holder that lost its core, is the work of the
// preemption sign and the back-off of the spin-only waits of the wait
// budget, so the count of four hides nothing that the base leaves open.
void test_four_threads_add_under_the_lock(TestRunnerCtx const& test) {
    Count count{};
    core::Tally ran{};
    ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{eff::testing::bg()}, test,
                                         "the lock under test and its count are the state of the run",
                                         ::fixy::thread::ThreadOptions{}, adder(count), adder(count),
                                         counted_adder(count, ran), counted_adder(count, ran))
        .expect("the thread door starts the four adders");
    std::uint64_t const sum = count.with(spin_ctx(), [](std::uint64_t& value) noexcept { return value; });
    CRUCIBLE_TEST_ASSERT(test, sum == 2 * kAddsOfEachThread + ran.read());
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

// A value of two words that a section writes one at a time, so a reader
// between the two writes sees half of it.
struct Pair {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

// The lock of the fork test, its fork hooks, and the flags of its writer.
constinit ::foundation::Locked<Pair> forked_lock{};
constinit core::Atomic<std::uint32_t> is_in_section{0U};
constinit core::Atomic<std::uint32_t> may_leave_section{0U};

// The open envelopes of the heap of the forking thread, right before and right after the wait
// of the prepare hook of the lock.
constinit core::Atomic<std::uint64_t> open_before_the_hold{0U};
constinit core::Atomic<std::uint64_t> open_after_the_hold{0U};

[[nodiscard]] std::uint64_t count_open_envelopes() noexcept {
    return ::foundation::alloc::current_heap().census().open_envelopes().raw();
}

void hold_forked_lock() noexcept {
    open_before_the_hold.store_release(count_open_envelopes());
    forked_lock.hold_for_fork(spin_ctx(), ::foundation::detail::LockedForkKey{});
    open_after_the_hold.store_release(count_open_envelopes());
}

void give_forked_lock() noexcept { forked_lock.give_after_fork(::foundation::detail::LockedForkKey{}); }

// The hook of the test that lets the writer finish its section.  It registers
// after the hooks of the lock, so its prepare runs first, and the prepare of
// the lock then waits for the writer in its section.
void let_writer_leave() noexcept { may_leave_section.store_release(1U); }

// One thread writes the first word, and spins in the section until a fork
// starts.  The thread of the fork forks while the writer is in the section.
// The prepare hook of the lock waits for the section, so the child sees both
// words.  The child hook gives back the claim of the forking thread, which
// the thread of the child holds, so the child takes the lock.  A child with
// no hooks would see the second word zero, and its take would fail on the
// claim of a thread that the child lacks.
//
// The section goes on for some milliseconds after the fork starts, so the wait of the hook
// sleeps.  The thread of the fork frees a block of another heap first, so its outbox has an
// open envelope.  A hook does no work of the heap, so the envelope is still open after the
// wait.  The block comes from the heap itself, because a build with a sanitizer takes the
// block of a Box from the allocator of the sanitizer, and its end opens no envelope.
void test_a_fork_waits_for_a_section(TestRunnerCtx const& test) {
    os::register_fork_hooks(
        os::ForkHooks{.prepare = &hold_forked_lock, .parent = &give_forked_lock, .child = &give_forked_lock})
        .expect("the lock of the test takes a row");
    os::register_fork_hooks(os::ForkHooks{.prepare = &let_writer_leave, .parent = nullptr, .child = nullptr})
        .expect("the hook of the writer takes a row");
    auto writer = [] noexcept {
        forked_lock.with(spin_ctx(), [](Pair& pair) noexcept {
            pair.first = 7;
            is_in_section.store_release(1U);
            while (may_leave_section.load_acquire() == 0U) {
                CRUCIBLE_SPIN_PAUSE;
            }
            for (std::uint32_t turn = 0; turn < 100000U; ++turn) {
                CRUCIBLE_SPIN_PAUSE;
            }
            pair.second = 7;
        });
    };
    alloc::SizeClass const block_class =
        alloc::SizeClass::check(std::uint8_t{1}).expect("the class 1 is a class of the heap");
    alloc::AddressWord const block_of_this_heap =
        RawHeap::allocate(test.cap(), alloc::claim_thread_heap(test.cap().alloc), block_class);
    auto forker = [block_class, block_of_this_heap]() noexcept {
        eff::Test const freeing = eff::testing::test();
        RawHeap::release_any(freeing, alloc::claim_thread_heap(freeing.alloc), block_class, block_of_this_heap);
        while (is_in_section.load_acquire() == 0U) {
            CRUCIBLE_SPIN_PAUSE;
        }
        TestRunnerCtx const fork_test{eff::testing::test()};
        ::fixy::check::expect_dies(
            fork_test,
            [] noexcept {
                Pair const seen = forked_lock.try_with([](Pair& pair) noexcept { return pair; })
                                      .expect("the child takes the lock after its child hook");
                core::fatal("the child saw {} {}", seen.first, seen.second);
            },
            "the child saw 7 7");
    };
    ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{eff::testing::bg()}, test,
                                         "the lock under test and its flags are the state of the run",
                                         ::fixy::thread::ThreadOptions{}, std::move(writer), std::move(forker))
        .expect("the thread door starts the writer and the forker");
    CRUCIBLE_TEST_ASSERT(test, forked_lock.try_with([](Pair& pair) noexcept { return pair.second; })
                                   .is_some_and([](std::uint64_t second) noexcept { return second == 7; }));
    CRUCIBLE_TEST_ASSERT(test, open_before_the_hold.load_acquire() == 1U);
    CRUCIBLE_TEST_ASSERT(test, open_after_the_hold.load_acquire() == 1U);
}

}  // namespace

int main() {
    TestRunnerCtx const test{eff::testing::test()};
    test_a_free_lock_runs_each_body(test);
    test_a_held_lock_runs_out_the_turns(test);
    test_four_threads_add_under_the_lock(test);
    test_a_take_by_the_holder_ends_the_child(test);
    test_a_fork_waits_for_a_section(test);
    ::fixy::check::pass(test, "test_locked: all PASSED\n");
    return 0;
}
