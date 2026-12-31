#pragma once

// A latch of two parties: one opener and one waiter.  A join of a pool waits
// on one for the end of the half that a thief took, and the thief opens it.
//
// Protocol
//   The word holds closed or open, and a mark for a waiter that sleeps.  It is a
//   SleeperWord (foundation/os/SleeperWord.h), whose protocol loses no wake.
//     opener  open() changes the word to open, so the writes of the opener
//             before the open reach the waiter.  A marked word takes a futex
//             wake of the waiter.
//     waiter  is_open() reads the word with acquire order.  wait<Policy>()
//             calls its poll and tests the word until the time of the policy
//             passes.  The poll is the work that the waiter does in
//             the meantime, such as a steal of a pool.  The waiter then posts
//             the outbox of the heap of the thread, marks the word, and sleeps.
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
//   The wait takes the policy SpinFor of fixy/concurrent/EventCount.h.  An
//   open that wakes and a wait that parks
//   make a system call, so the doors take a context that may use the futex,
//   or, for the open, the key of the futex call that such a context minted,
//   as ParkWord holds it.  The spin reads the counter of the core, and the
//   park flushes the outbox, so a wait takes a context that owns Nondet and
//   Alloc.

#include <fixy/concurrent/EventCount.h>
#include <fixy/os/Futex.h>
#include <foundation/Linear.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/DoorGates.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/SleeperWord.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>

#include <cstdint>

namespace fixy::concurrent {

// A poll of a waiter: a call with no argument that does not throw.  Its
// value, when it gives one, is not read.  The wait calls it many times with
// no consume, so it holds no linear value by value (LentCall of
// foundation/Linear.h).
template <class Poll>
concept LatchPoll = ::foundation::linear::LentNothrowCall<Poll&>;

class alignas(64) PairLatch : ::foundation::Pinned<PairLatch> {
public:
    constexpr PairLatch() noexcept = default;

    // The opener: opens the latch and wakes a parked waiter.  Complexity: one
    // exchange, and one futex wake only when the waiter parks.
    void open(::fixy::futex::FutexKey /*key*/) noexcept { word_.change_to<LatchState::open>(); }
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    void open(Ctx const& ctx) noexcept {
        open(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx));
    }

    // The opener of a waiter that parks elsewhere (park elsewhere): opens the
    // latch with no futex wake, and gives true when the waiter marked the
    // latch parked.  Complexity: one exchange.
    [[nodiscard]] bool open_and_test_parked() noexcept { return word_.change_with_no_wake<LatchState::open>(); }

    // The test of the waiter, with acquire order.
    [[nodiscard]] bool is_open() const noexcept { return word_.holds<LatchState::open>(); }

    // True when the waiter marked the latch, for a test that opens
    // a latch only after its waiter took the park path.  The door takes a
    // context that owns Test.
    template <class Ctx>
        requires ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
    [[nodiscard]] bool is_parked_for_test(Ctx const& /*ctx*/) const noexcept {
        return word_.is_marked();
    }

    // The waiter that parks elsewhere (park elsewhere): marks a closed latch,
    // and gives false when the latch is open.  A failure reads the word with
    // acquire order, so the writes of the opener reach the waiter.
    // Complexity: one CAS.
    [[nodiscard]] bool try_mark_parked() noexcept { return word_.try_mark_from<LatchState::closed>(); }

    // Closes an open latch for its next use (one shot).  Only the waiter
    // calls it, after its wait ended.  Complexity: one load and one store.
    void rearm() noexcept {
        CRUCIBLE_FATAL_INVARIANT(is_open());
        word_.restart(LatchState::closed);
    }

    // The waiter: polls and tests until the latch opens (the protocol).  The
    // wait posts the open envelopes of the heap of the thread before it sleeps,
    // so no remote free waits in its outbox while it sleeps
    // (foundation/alloc/Outbox.h).  The context owns Alloc for that
    // (CtxFitsWaitPolicy).  No capture of the poll can keep a borrow of a
    // local of the poll past one call (RepeatGates of
    // foundation/core/DoorGates.h).  The wait calls the poll from a closure of
    // its own, so it asks the poll here, and it waits with no second question
    // (UnaskedWait of foundation/os/WaitEngine.h).
    template <class Policy = DefaultSpin, class Ctx, LatchPoll Poll>
        requires CtxFitsWaitPolicy<Ctx, Policy> && ::fixy::futex::CtxMayUseFutex<Ctx>
              && ::foundation::core::RepeatGates<Poll>
    void wait(Ctx const& ctx, Poll&& poll) noexcept {
        ::foundation::core::repeat_body_t<Poll>& poll_once = poll;
        auto has_opened = [this, &poll_once]() noexcept {
            static_cast<void>(::foundation::linear::call_lent(poll_once));
            return is_open();
        };
        // The spin is the one of the engine of foundation/os/WaitEngine.h, for
        // the time of the policy.  The park posts the outbox and sleeps on the
        // word until the opener wakes it.
        ::foundation::os::WaitBudget const budget = wait_budget_of<Policy>(
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx));
        auto park = [this, &ctx]() noexcept {
            word_.sleep_one_time(::foundation::alloc::flush_thread_outbox(
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx)));
            return ::foundation::os::ParkOutcome::woke;
        };
        ::foundation::os::WaitOutcome const outcome =
            ::foundation::os::detail::UnaskedWait::spin_then_park(budget, has_opened, park);
        CRUCIBLE_FATAL_INVARIANT(outcome == ::foundation::os::WaitOutcome::held);
    }

    // A poll that keeps a borrow past its call binds to this overload, so the
    // refusal gives its reason.
    template <class Policy = DefaultSpin, class Ctx, LatchPoll Poll>
        requires ::foundation::core::StoringRepeatBody<Poll>
    void wait(Ctx const&, Poll&&) = delete(CRUCIBLE_WAIT_BODY_REFUSAL);

private:
    // The state of the latch (the protocol).
    enum class LatchState : std::uint32_t {
        closed[[= ::foundation::os::waited_on{}]] = 0,
        open[[= ::foundation::os::ends_waits{}]] = 1,
    };

    ::foundation::os::SleeperWord<LatchState> word_{LatchState::closed};
    // The bytes after the word, so the latch holds no padding byte.
    ::foundation::core::FixedArray<std::uint8_t, 60> const pad_{};
};

}  // namespace fixy::concurrent
