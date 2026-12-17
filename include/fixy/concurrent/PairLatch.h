#pragma once

// A latch of two parties: one opener and one waiter.  A join of a pool waits
// on one for the end of the half that a thief took, and the thief opens it.
//
// Protocol
//   The word holds closed, open or parked.
//     opener  open() exchanges the word to open, with acq_rel order, so the
//             writes of the opener before the open reach the waiter.  A word
//             that held parked takes a futex wake of the waiter.
//     waiter  is_open() reads the word with acquire order.  wait<Policy>()
//             calls its poll and tests the word until the spin budget of the
//             policy passes.  The poll is the work that the waiter does in
//             the meantime, such as a steal of a pool.  A policy that parks
//             then moves the word from closed to parked with a CAS of acq_rel
//             order and sleeps on the word while it holds parked.  A CAS that
//             fails read open, with acquire order, so the writes of the
//             opener reach the waiter on that path too.
//   So an open before the CAS of the waiter makes the CAS fail, and an open
//   after it reads parked and wakes the waiter.  No wake is lost.  The CAS
//   and the exchange of the opener are two steps on one word, so their order
//   needs no seq_cst step.
//
// Park elsewhere
//   A waiter that parks on a word of its own, such as the slot of a joiner
//   in the roster of a pool, marks the latch with try_mark_parked() before
//   it parks.  Its opener calls open_and_test_parked(), which makes no futex
//   wake, and wakes the waiter where it parks when the call gives true.  A
//   latch takes one of the two forms for its life: a waiter that parks on the
//   word of the latch needs the wake of open().
//
// One shot
//   A latch opens one time for each use.  rearm() closes an open latch for
//   its next use, and the latch must be open: the waiter calls it after its
//   wait ended, so the opener ended its exchange, and only a futex wake of
//   the opener can still follow.  That late wake can end a later park early,
//   and the park then tests its word again.  A rearm of a latch that is not
//   open ends the process, because the opener of the earlier use could then
//   open the later use.  A JobFrame in a slot of a pool rearms its latch
//   before its slot takes the next job.  A primitive of many phases keeps a
//   sense or an epoch word of its own, so no late opener of one phase opens
//   the next.
//
// Gate
//   The wait takes the policy types Spin and SpinThenPark of
//   fixy/concurrent/EventCount.h.  An open that wakes and a wait that parks
//   make a system call, so the doors take a context that may use the futex,
//   or the key of the futex call that such a context minted, as ParkWord
//   holds it.  The spin reads the counter of the core, so a wait that parks
//   takes the bare tag of Nondet.

#include <fixy/concurrent/EventCount.h>
#include <fixy/os/Futex.h>
#include <fixy/os/SpinBudget.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/SpinHint.h>

#include <cstdint>

namespace fixy::concurrent {

// A poll of a waiter: a call with no argument that does not throw.  Its
// value, when it gives one, is not read.
template <class Poll>
concept LatchPoll = std::is_nothrow_invocable_v<Poll&>;

class alignas(64) PairLatch : ::foundation::Pinned<PairLatch> {
public:
    constexpr PairLatch() noexcept = default;

    // The opener: opens the latch and wakes a parked waiter.  Complexity: one
    // exchange, and one futex wake only when the waiter parks.
    void open(::fixy::futex::FutexKey key) noexcept {
        if (word_.exchange_acq_rel(LatchState::open) == LatchState::parked) [[unlikely]]
            wake_(key);
    }
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    void open(Ctx const& ctx) noexcept {
        open(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx));
    }

    // The opener of a waiter that parks elsewhere (park elsewhere): opens the
    // latch with no futex wake, and gives true when the waiter marked the
    // latch parked.  Complexity: one exchange.
    [[nodiscard]] bool open_and_test_parked() noexcept {
        return word_.exchange_acq_rel(LatchState::open) == LatchState::parked;
    }

    // The test of the waiter, with acquire order.
    [[nodiscard]] bool is_open() const noexcept { return word_.load_acquire() == LatchState::open; }

    // The waiter that parks elsewhere (park elsewhere): moves the latch from
    // closed to parked, and gives false when the latch is open.  A failure
    // reads the word with acquire order, so the writes of the opener reach
    // the waiter.  Complexity: one CAS.
    [[nodiscard]] bool try_mark_parked() noexcept {
        return word_.try_move_acq_rel(LatchState::closed, LatchState::parked);
    }

    // Closes an open latch for its next use (one shot).  Only the waiter
    // calls it, after its wait ended.  Complexity: one load and one store.
    void rearm() noexcept {
        CRUCIBLE_FATAL_INVARIANT(is_open());
        word_.store_release(LatchState::closed);
    }

    // The waiter: polls and tests until the latch opens (the protocol).
    template <class Policy, LatchPoll Poll>
        requires WaitPolicy<Policy> && ::foundation::linear::HoldsNoLinearValue<Poll>
    void wait(::fixy::futex::FutexKey key, ::foundation::effects::cap::Nondet nondet, Poll&& poll) noexcept {
        auto const has_opened = [this, &poll]() noexcept {
            static_cast<void>(::foundation::linear::call_lent(poll));
            return is_open();
        };
        if constexpr (!Policy::should_park) {
            static_cast<void>(key);
            static_cast<void>(nondet);
            ::foundation::os::SpinArm const arm = ::foundation::os::spin_choice_of_process().plain;
            while (!has_opened()) {
                ::foundation::os::spin_turn(arm);
            }
        } else {
            if (::fixy::time::spin_until(nondet, ::fixy::time::SpinDeadline::after(nondet, Policy::budget),
                                         has_opened)) {
                return;
            }
            if (!word_.try_move_acq_rel(LatchState::closed, LatchState::parked)) return;
            while (word_.load_acquire() == LatchState::parked) {
                static_cast<void>(
                    ::fixy::futex::detail::wait_on(key, word_, LatchState::parked, ::foundation::core::none)
                        .expect("the kernel refused the futex wait of a latch on its own word"));
            }
        }
    }
    template <class Policy, class Ctx, LatchPoll Poll>
        requires CtxFitsWaitPolicy<Ctx, Policy> && ::fixy::futex::CtxMayUseFutex<Ctx>
              && ::foundation::linear::HoldsNoLinearValue<Poll>
    void wait(Ctx const& ctx, Poll&& poll) noexcept {
        wait<Policy>(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx),
                     ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx),
                     static_cast<Poll&&>(poll));
    }

private:
    // The state of the latch (the protocol).
    enum class LatchState : std::uint32_t {
        closed = 0,
        open = 1,
        parked = 2,
    };

    void wake_(::fixy::futex::FutexKey key) noexcept {
        static_cast<void>(::fixy::futex::detail::wake_waiters(key, word_, 1)
                              .expect("the kernel refused the futex wake of a latch on its own word"));
    }

    ::fixy::futex::StateWord<LatchState> word_{LatchState::closed};
    // The bytes after the word, so the latch holds no padding byte.
    ::foundation::core::FixedArray<std::uint8_t, 60> const pad_{};
};

}  // namespace fixy::concurrent
