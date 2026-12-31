// The word of a park on its own state (foundation/os/SleeperWord.h).  The model
// checker runs each order of its steps (test/model/test_model_sleeper_word.cpp).
// These cases run on the threads and the futex of the host.
//
//   - On one thread, each door gives the state with no mark, and each change
//     tells if a waiter marked the word.
//   - A count keeps the mark of its waiter until its last step.
//   - A thread that takes a state over wakes the waiter that slept in it, and the waiter
//     sleeps again in the next state.
//   - Two waiters sleep with no spin, and the change that comes after their mark
//     ends both waits.

#include <foundation/os/SleeperWord.h>

#include <foundation/os/SleeperWait.h>
#include <foundation/os/WaitBudget.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include "../bounded_wait.h"

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::bounded_wait::wait_for;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

enum class DoorState : std::uint32_t {
    closed[[= os::waited_on{}]],
    open[[= os::ends_waits{}]],
};
using DoorWord = os::SleeperWord<DoorState>;

struct PartsLeft final {
    std::uint32_t raw = 0;

    [[nodiscard]] constexpr bool is_waited_on() const noexcept { return raw != 0; }
};
using PartsWord = os::SleeperWord<PartsLeft>;

void each_door_gives_the_state_with_no_mark(TestRunnerCtx const& test) {
    DoorWord word{DoorState::closed};
    CRUCIBLE_TEST_ASSERT(test, word.load_acquire() == DoorState::closed && !word.has_ended() && !word.is_marked());
    CRUCIBLE_TEST_ASSERT(test, word.try_mark_from<DoorState::closed>() && word.is_marked());
    CRUCIBLE_TEST_ASSERT(test, word.load_acquire() == DoorState::closed && !word.holds<DoorState::open>());
    // A second mark finds the first one.
    CRUCIBLE_TEST_ASSERT(test, word.try_mark_from<DoorState::closed>());
    CRUCIBLE_TEST_ASSERT(test, word.change_with_no_wake<DoorState::open>());
    CRUCIBLE_TEST_ASSERT(test, word.holds<DoorState::open>() && word.has_ended() && !word.is_marked());
    CRUCIBLE_TEST_ASSERT(test, !word.try_mark_from<DoorState::closed>() && !word.is_marked());
    word.restart(DoorState::closed);
    CRUCIBLE_TEST_ASSERT(test, !word.change_with_no_wake<DoorState::open>());
    // A sleep in a state that ends the waits returns at once.
    word.sleep_one_time(os::KeepsOutbox{"this thread of the test freed nothing"});
    CRUCIBLE_TEST_ASSERT(test, word.holds<DoorState::open>());
    pass(test, "  each_door_gives_the_state_with_no_mark: PASSED\n");
}

void a_count_keeps_the_mark_until_its_last_step(TestRunnerCtx const& test) {
    PartsWord parts{PartsLeft{2}};
    CRUCIBLE_TEST_ASSERT(test, parts.try_mark_from<PartsLeft{2}>());
    CRUCIBLE_TEST_ASSERT(test, parts.step_down().raw == 2 && parts.is_marked() && !parts.has_ended());
    CRUCIBLE_TEST_ASSERT(test, parts.step_down().raw == 1 && parts.has_ended() && parts.load_acquire().raw == 0);
    pass(test, "  a_count_keeps_the_mark_until_its_last_step: PASSED\n");
}

// The owner of a state moves it to a second state that threads wait on.  The waiter that slept
// in the first state wakes, marks the second one, and sleeps again.  With no wake, the second
// state would never get a mark, and the change at the end would wake nobody.
void a_take_over_wakes_its_sleeper(TestRunnerCtx const& test) {
    PartsWord one_thread{PartsLeft{4}};
    CRUCIBLE_TEST_ASSERT(test,
                         !one_thread.try_take_over(PartsLeft{3}, PartsLeft{9}) && one_thread.load_acquire().raw == 4);
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    constexpr std::uint32_t kRounds = 200;
    for (std::uint32_t round = 0; round < kRounds; ++round) {
        PartsWord parts{PartsLeft{4}};
        auto wait = [&parts]() noexcept {
            os::wait_until_ended(parts, os::WaitBudget::zero(),
                                 []() noexcept { return os::KeepsOutbox{"this thread of the test freed nothing"}; });
        };
        auto own = [&parts]() noexcept {
            TestRunnerCtx const owner{::foundation::effects::testing::test()};
            wait_for("the mark of the first state", [&parts]() noexcept { return parts.is_marked(); });
            CRUCIBLE_TEST_ASSERT(owner, parts.try_take_over(PartsLeft{4}, PartsLeft{9}));
            wait_for("the mark of the second state", [&parts]() noexcept { return parts.is_marked(); });
            CRUCIBLE_TEST_ASSERT(owner, parts.load_acquire().raw == 9);
            parts.change_to<PartsLeft{0}>();
        };
        ::fixy::thread::run_joined_raw_probe(bg, test, "a waiter and an owner share one word on purpose",
                                             ::fixy::thread::ThreadOptions{}, std::move(wait), std::move(own))
            .expect("the host starts the two threads of the test");
        CRUCIBLE_TEST_ASSERT(test, parts.has_ended() && !parts.is_marked());
    }
    pass(test, "  a_take_over_wakes_its_sleeper: PASSED\n");
}

// The changer opens the door only after a waiter marked it, so in each round at least one
// waiter takes the path of the sleep.  A lost wake leaves the round with no end.
void a_change_ends_each_sleep(TestRunnerCtx const& test) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    core::Atomic<std::uint32_t> ended{0};
    constexpr std::uint32_t kRounds = 200;
    for (std::uint32_t round = 0; round < kRounds; ++round) {
        DoorWord word{DoorState::closed};
        auto wait = [&word, &ended]() noexcept {
            os::wait_until_ended(word, os::WaitBudget::zero(),
                                 []() noexcept { return os::KeepsOutbox{"this thread of the test freed nothing"}; });
            static_cast<void>(ended.fetch_add_acq_rel(1));
        };
        auto change = [&word]() noexcept {
            while (!word.is_marked())
                CRUCIBLE_SPIN_PAUSE;
            word.change_to<DoorState::open>();
        };
        auto second_wait = wait;
        ::fixy::thread::run_joined_raw_probe(bg, test, "two waiters and a changer share one word on purpose",
                                             ::fixy::thread::ThreadOptions{}, std::move(wait), std::move(second_wait),
                                             std::move(change))
            .expect("the host starts the three threads of the test");
    }
    CRUCIBLE_TEST_ASSERT(test, ended.load_acquire() == 2 * kRounds);
    pass(test, "  a_change_ends_each_sleep: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    each_door_gives_the_state_with_no_mark(test);
    a_count_keeps_the_mark_until_its_last_step(test);
    a_take_over_wakes_its_sleeper(test);
    a_change_ends_each_sleep(test);
    pass(test, "test_os_sleeper_word: PASSED\n");
    return 0;
}
