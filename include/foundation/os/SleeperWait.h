#pragma once

// The wait on a SleeperWord (foundation/os/SleeperWord.h): a spin, and then sleeps.
//
//   wait_until_ended(word, budget, before_sleep)
//                             waits until a state ends the waits
//   wait_until_ended(word, spin, before_sleep)
//                             the same with a named spin
//   wait_until_ended_at_most(word, spin, time, before_sleep)
//                             the same, which gives up after a sleep of the whole time
//   wait_while<kState>(word, spin, before_sleep)
//                             waits while the word holds one state
//   SpinTime, DozeSpin        the two names of a spin: a stated time, such as kShortSpin
//                             behind a short holder, and the longer spin of a doze behind
//                             a holder that can stand for some tens of microseconds
//
// The spin is the one of the engine (foundation/os/WaitEngine.h).  It ends with its
// budget, or at the sign of a lost core.  Then the thread sleeps on the word until its
// state ends the waits.  before_sleep() answers for the outbox of the thread before each
// sleep: it gives the proof of a flush, or the reason why the thread keeps its open
// envelopes (the sleep of foundation/os/SleeperWord.h).
//
// A wait with a named spin reads the facts of the process (foundation/os/WaitBudget.h).
// They change only the time of the spin, so such a wait takes no tag of Nondet, as the
// lock of fixy/os/SpinLock.h takes none.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/os/SleeperWord.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>

#include <concepts>
#include <type_traits>

namespace foundation::os {

// The spin of a doze: kDozeSpin, a shorter time in a process with a CPU limit, or the default
// spin that the program set (default spin of foundation/os/WaitBudget.h).
struct DozeSpin final {};

// The name of a spin.
template <class Spin>
concept NamesASpin = std::same_as<Spin, SpinTime> || std::same_as<Spin, DozeSpin>;

namespace detail {

[[nodiscard]] inline WaitBudget budget_of_spin(SpinTime time) noexcept {
    return process_wait_facts.read_stated_budget(time);
}
[[nodiscard]] inline WaitBudget budget_of_spin(DozeSpin /*spin*/) noexcept {
    return process_wait_facts.read_doze_budget();
}

}  // namespace detail

// A body that answers for the outbox of its thread before a sleep.  The wait calls it
// before each sleep, so it holds no linear value by value (LentCall of
// foundation/Linear.h).
template <class BeforeSleep>
concept AnswersForTheOutbox =
    ::foundation::linear::LentNothrowCall<BeforeSleep const&> && requires(BeforeSleep const& before_sleep) {
        { before_sleep() } noexcept -> OutboxAnswer;
    };

// Waits until the word holds a state that ends the waits.  Complexity: the spin of the
// budget, and then one system call for each sleep.
template <SleeperState State, AnswersForTheOutbox BeforeSleep>
void wait_until_ended(SleeperWord<State>& word, WaitBudget const& budget, BeforeSleep const& before_sleep) noexcept {
    auto has_ended = [&word]() noexcept { return word.has_ended(); };
    auto park = [&word, &before_sleep]() noexcept {
        word.sleep_one_time(::foundation::linear::call_lent(before_sleep));
        return ParkOutcome::woke;
    };
    WaitOutcome const outcome = WaitEngine::spin_then_park(budget, has_ended, park);
    CRUCIBLE_FATAL_INVARIANT(outcome == WaitOutcome::held);
}
template <SleeperState State, NamesASpin Spin, AnswersForTheOutbox BeforeSleep>
void wait_until_ended(SleeperWord<State>& word, Spin spin, BeforeSleep const& before_sleep) noexcept {
    wait_until_ended(word, detail::budget_of_spin(spin), before_sleep);
}

// The same wait, which gives up after a sleep of the whole time.  held tells that the state
// ended the waits.  gave_up tells that the time passed, and a change can still come right
// after it (sleep_at_most of foundation/os/SleeperWord.h).  Complexity: as wait_until_ended.
template <SleeperState State, AnswersForTheOutbox BeforeSleep>
[[nodiscard]] WaitOutcome wait_until_ended_at_most(SleeperWord<State>& word, WaitBudget const& budget,
                                                   SleepMilliseconds time, BeforeSleep const& before_sleep) noexcept {
    auto has_ended = [&word]() noexcept { return word.has_ended(); };
    auto park = [&word, &before_sleep, time]() noexcept {
        NapEnd const end = word.sleep_at_most(::foundation::linear::call_lent(before_sleep), time);
        return end == NapEnd::time_passed ? ParkOutcome::gave_up : ParkOutcome::woke;
    };
    return WaitEngine::spin_then_park(budget, has_ended, park);
}
template <SleeperState State, NamesASpin Spin, AnswersForTheOutbox BeforeSleep>
[[nodiscard]] WaitOutcome wait_until_ended_at_most(SleeperWord<State>& word, Spin spin, SleepMilliseconds time,
                                                   BeforeSleep const& before_sleep) noexcept {
    return wait_until_ended_at_most(word, detail::budget_of_spin(spin), time, before_sleep);
}

// Waits while the word holds kState, on which threads wait, and returns at each other state.
// A second state that threads wait on can come before the sleep.  The thread then sleeps
// until that state changes, and it returns after it.  Complexity: as wait_until_ended.
template <auto kState, NamesASpin Spin, AnswersForTheOutbox BeforeSleep>
    requires IsWaitedOn<kState>
void wait_while(SleeperWord<std::remove_cvref_t<decltype(kState)>>& word, Spin spin,
                BeforeSleep const& before_sleep) noexcept {
    auto has_left = [&word]() noexcept { return detail::number_of(word.load_acquire()) != detail::number_of(kState); };
    auto park = [&word, &before_sleep]() noexcept {
        word.sleep_one_time(::foundation::linear::call_lent(before_sleep));
        return ParkOutcome::woke;
    };
    WaitOutcome const outcome = WaitEngine::spin_then_park(detail::budget_of_spin(spin), has_left, park);
    CRUCIBLE_FATAL_INVARIANT(outcome == WaitOutcome::held);
}

}  // namespace foundation::os
