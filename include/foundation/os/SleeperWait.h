#pragma once

// The wait on a SleeperWord (foundation/os/SleeperWord.h): a spin, and then sleeps.
//
//   wait_until_ended(word, budget, before_sleep)
//
// The spin is the one of the engine (foundation/os/WaitEngine.h).  It ends with its
// budget, or at the sign of a lost core.  Then the thread sleeps on the word until its
// state ends the waits.  before_sleep() answers for the outbox of the thread before each
// sleep: it gives the proof of a flush, or the reason why the thread keeps its open
// envelopes (the sleep of foundation/os/SleeperWord.h).
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/os/SleeperWord.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>

namespace foundation::os {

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

}  // namespace foundation::os
