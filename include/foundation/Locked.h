#pragma once

// Locked<T>: one value of T and the lock that guards it.  The lock is the
// claim of a thread (Atomic<ThreadIdentity, ThreadClaim> of
// foundation/core/Atomic.h) on its own cache line, so the cell names the
// thread that holds the lock.  Each door takes the lock, lends T& to a body,
// and gives the lock back.  So no code reads the value outside the lock, and
// each take has one release, by its holder.
//
//   locked.try_with(body)            the lock when it is free, with no wait:
//                                    the result of body, or no value
//   locked.with_turns(turns, body)   the lock after at most turns pauses of a
//                                    spin: the result of body, or no value
//                                    when the turns run out
//   locked.with(ctx, body)           the lock after a wait with no bound: the
//                                    result of body
//
// Holder check
//   A door that the holder of the lock calls, such as from its own body, ends
//   the process: its spin would wait for itself and never end, and its try
//   would fail in silence.  A release by a thread that does not hold the
//   claim ends the process too (the claim cell).
//
// Effect of a wait
//   with waits until the holder gives the lock back, a wait with no bound.  So
//   its context owns Div (foundation/effects/Effect.h), and it owns neither
//   IO nor Block: either one lets the holder make a system call or block in
//   the section while each waiter waits.  The context owns Alloc too, because a
//   long wait sleeps, and the thread then posts its outbox first
//   (foundation/effects/DozeRight.h).  try_with does not wait.  with_turns
//   waits at most its turns and reads no clock, so it takes no context.  A
//   caller with no context, such as the release of a span at the end of an
//   owner of pages, takes the lock through it.  Its turns are a stated
//   multiple of the longest section of the lock, so only a holder that lost
//   its core runs them out.  Whether the turns run out depends on the
//   schedule of the threads.  So a caller whose answer depends on the
//   give-up states it with its own Nondet tag, and a caller whose two arms
//   give the same answer at a different cost needs no tag (the rule of
//   fixy/os/SpinBudget.h).
//
// Spin
//   A waiter reads the claim and pauses while a thread holds it, and it tries
//   the claim only when a read finds the claim free.  So the cache line stays
//   shared while the holder runs, and the holder pays no miss for its
//   release.  The wait of with and hold_for_fork is the back-off of
//   foundation/os/WaitEngine.h: the turns between two reads of the claim
//   double after each read that finds it held, from one turn up to
//   kMostBackOffTurns.  So a waiter of a short section reads the claim again after a
//   few turns, and a waiter that spins finds a free claim at most
//   kMostBackOffTurns turns after the release.  One thread that holds the lock for longer
//   than the default spin of the process has most often lost its core.  So the waiter then
//   sleeps for 50 to 200 microseconds between two spins, and the holder can take its core
//   (long back-off of that header).  A lock that goes from thread to thread keeps its
//   waiters awake.
//   with_turns reads the claim after each pause of its turns, and it never sleeps.
//
// Body
//   A body takes T& with no throw, its result leaves the lock (void, or a
//   value that borrows only from calls and fits a Record), and it passes the gates of
//   a body (FrameGates of foundation/core/DoorGates.h).  A capture by
//   reference can still store a borrow of T in an object outside the lock, as
//   for each frame door.  The body reaches no worker and no host of a pool
//   (parks_its_caller of foundation/Transfer.h).  A join in the section would
//   sleep there, or it would run a job that takes the same lock, and the holder
//   check would end the process.
//
// Fork
//   A child after a fork holds only the thread that called fork.  A thread
//   that held the lock at the fork can be in the middle of its section, so a
//   child that freed its claim would read a half-written value.  So the owner
//   of a lock of the process registers fork hooks (foundation/os/Fork.h):
//
//   locked.hold_for_fork(ctx, key)   the prepare hook takes the lock with no
//                                    body and keeps it past its return, so
//                                    no section is open at the fork
//   locked.give_after_fork(key)      the parent hook and the child hook give
//                                    the lock back with the holder door
//
//   The child runs as a copy of the forking thread, whose thread control
//   block keeps its address, so the claim of the forking thread is the claim
//   of the thread of the child (ThreadIdentity of foundation/core/Atomic.h),
//   and only the holder frees a claim, also in the child.  The wait of the
//   prepare hook has no bound, so its context owns Div.  Its length is
//   the longest section of a holder of the lock.  Both doors take the key
//   detail::LockedForkKey, and the rule owners admits the key only in the
//   fork hooks of the owners of a lock.
//
// A Locked neither copies nor moves (Pinned): a waiter spins on the address
// of its claim.  A const Locked lends nothing.

#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Record.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/DozeRight.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/OutboxAnswer.h>
#include <foundation/os/WaitEngine.h>

#include <cstdint>
#include <type_traits>

namespace foundation {

// The domain of a count of the turns of a spin.
struct SpinTurnDomain final {};

// A count of the turns of a spin.  One turn is one read of the claim and one
// CRUCIBLE_SPIN_PAUSE.
using SpinTurns = core::CountOf<SpinTurnDomain, std::uint32_t>;

// A context that may wait in hold_for_fork: it owns Div, because the wait
// has no exit until the release, and it owns neither IO nor Block.  A context
// that owns one of the two narrows its row first (in_row of
// foundation/effects/Ctx.h).
template <class CtxT>
concept SpinWaitCtx = effects::IsCtx<CtxT> && effects::CtxOwnsCapability<CtxT, effects::Effect::Div>
                   && !effects::CtxOwnsAnyOf<CtxT, effects::Effect::IO, effects::Effect::Block>;

// A context that may wait in with: the same, and it owns Alloc too, because a long wait
// sleeps, and the thread posts its outbox before each sleep (foundation/effects/DozeRight.h).
template <class CtxT>
concept LockWaitCtx = SpinWaitCtx<CtxT> && effects::CtxMayDoze<CtxT>;

// A result that leaves the lock: void, or a value that borrows only from calls
// (BorrowsOnlyFromCalls of foundation/core/Choice.h) and fits a Record.  A borrow
// of the value of the lock would name data that a later holder writes.
template <class Given>
concept LeavesTheLock =
    std::is_void_v<Given> || (core::BorrowsOnlyFromCalls<Given> && core::RecordElement<std::remove_cv_t<Given>>);

// A body of a door of Locked<T> (the body of the header comment).  Neither the body nor
// the value reaches a door that parks its caller, such as a join of a worker of a pool.
template <class Body, class T>
concept LockBody = core::LentElement<T> && ::foundation::linear::LentNothrowCall<Body&&, T&>
                && LeavesTheLock<::foundation::linear::lent_result_t<Body&&, T&>> && core::FrameGates<Body>
                && transfer::ReachesNoParkingDoor<Body, T>;

namespace detail {

// The key of the fork doors of a lock (the fork).  Its constructors are
// user-provided, so no bit_cast builds one, and the rule owners admits a use
// of it only in the fork hooks of the owners of a lock.
class LockedForkKey final {
public:
    constexpr LockedForkKey() noexcept {}
    constexpr LockedForkKey(LockedForkKey const& /*other*/) noexcept {}
    LockedForkKey& operator=(LockedForkKey const&) = delete("a key lives for one call of a door");
};

}  // namespace detail

template <class T>
    requires std::is_object_v<T> && (!std::is_const_v<T>) && std::is_nothrow_destructible_v<T>
class Locked final : Pinned<Locked<T>> {
    // The holder of the lock, or no thread.  Its own cache line, so the spin
    // of a waiter reads no line of the value.
    alignas(64) core::Atomic<core::ThreadIdentity, core::ThreadClaim> holder_{};
    alignas(64) T value_{};

    template <class Body>
    using given_t = ::foundation::linear::lent_result_t<Body&&, T&>;

    template <class Body>
    using held_t = core::Option<core::body_value_t<given_t<Body>>>;

    [[noreturn]] CRUCIBLE_COLD static void report_take_by_holder_() noexcept {
        core::fatal("Locked: a thread took a lock that it holds.  Its spin would wait for itself.  Leave the body of "
                    "the door before the next take.");
    }

    // Ends the process when the calling thread holds the lock.
    void refuse_holder_() const noexcept {
        if (holder_.is_held_by_caller()) [[unlikely]] {
            report_take_by_holder_();
        }
    }

    // Claims the lock after at most turns pauses of the spin: true when the
    // calling thread holds it.  Zero turns is one try.
    [[nodiscard]] bool claim_within_(std::uint32_t turns) noexcept {
        std::uint32_t left = turns;
        while (!holder_.try_claim_by_caller()) {
            do {
                if (left == 0) return false;
                --left;
                CRUCIBLE_SPIN_PAUSE;
            } while (holder_.load_acquire() != core::ThreadIdentity::no_thread);
        }
        return true;
    }

    // Claims the lock after a wait with no bound, whose turns between two
    // reads of the claim back off (the spin).  The back-off is a delay after
    // a release: a waiter at the cap reads the claim again only after
    // kMostBackOffTurns turns, so a lock can be free for about 4 us before the
    // next read, and for about 200 us while the waiter sleeps (back-off and long
    // back-off of foundation/os/WaitEngine.h).  A caller with a bound on the
    // latency of a handoff takes the lock through with_turns, which reads the
    // claim after each pause.  The progress of the wait is the holder, and before_sleep
    // answers for the outbox of the thread before each sleep.
    template <os::AnswersForTheOutbox BeforeSleep>
    void claim_with_no_bound_(BeforeSleep const& before_sleep) noexcept {
        auto const try_claim = [this]() noexcept { return holder_.try_claim_by_caller(); };
        auto const is_free = [this]() noexcept { return holder_.load_acquire() == core::ThreadIdentity::no_thread; };
        auto const holder = [this]() noexcept { return static_cast<std::uint64_t>(holder_.load_acquire()); };
        os::WaitEngine::claim_with_back_off(os::SpinSite::locked_claim, try_claim, is_free, holder, before_sleep);
    }

public:
    // A lock that no thread holds, over a value-initialized T.
    constexpr Locked() noexcept
        requires std::is_nothrow_default_constructible_v<T>
    = default;

    // A lock that no thread holds, over the value.
    constexpr explicit Locked(T value) noexcept
        requires std::is_nothrow_move_constructible_v<T>
        : value_{static_cast<T&&>(value)} {}

    ~Locked() = default;

    // Takes the lock when it is free, runs body on the value, and gives the
    // lock back.  The result of body, or no value when a thread holds the
    // lock.  Complexity: one compare-and-swap, and the cost of body.
    template <class Body>
        requires LockBody<Body, T>
    [[nodiscard]] held_t<Body> try_with(Body&& body) noexcept {
        refuse_holder_();
        if (!claim_within_(0U)) return core::none;
        if constexpr (std::is_void_v<given_t<Body>>) {
            ::foundation::linear::call_lent(static_cast<Body&&>(body), value_);
            holder_.release_by_caller();
            return held_t<Body>::some(core::Unit{});
        } else {
            held_t<Body> result =
                held_t<Body>::some(::foundation::linear::call_lent(static_cast<Body&&>(body), value_));
            holder_.release_by_caller();
            return result;
        }
    }

    // Takes the lock after at most turns pauses of the spin, runs body on the
    // value, and gives the lock back.  The result of body, or no value when
    // the turns run out.  Zero turns is one try, as try_with.  The some or
    // the none of the result depends on the schedule of the threads, so a
    // caller whose answer depends on the give-up states it with its own Nondet
    // tag (the rule of fixy/os/SpinBudget.h).  A caller whose two arms give
    // the same answer at a different cost needs no tag.  Complexity: at most
    // turns pauses, and the cost of body.
    template <class Body>
        requires LockBody<Body, T>
    [[nodiscard]] held_t<Body> with_turns(SpinTurns turns, Body&& body) noexcept {
        refuse_holder_();
        if (!claim_within_(turns.raw())) return core::none;
        if constexpr (std::is_void_v<given_t<Body>>) {
            ::foundation::linear::call_lent(static_cast<Body&&>(body), value_);
            holder_.release_by_caller();
            return held_t<Body>::some(core::Unit{});
        } else {
            held_t<Body> result =
                held_t<Body>::some(::foundation::linear::call_lent(static_cast<Body&&>(body), value_));
            holder_.release_by_caller();
            return result;
        }
    }

    // Takes the lock after a wait with no bound, runs body on the value, and
    // gives the lock back.  The result of body.  The context owns Div and
    // Alloc (LockWaitCtx).  Complexity: the wait for each earlier holder, and the
    // cost of body.
    template <LockWaitCtx CtxT, class Body>
        requires LockBody<Body, T>
    given_t<Body> with(CtxT const& ctx, Body&& body) noexcept {
        refuse_holder_();
        claim_with_no_bound_([&ctx]() noexcept {
            return alloc::flush_thread_outbox(effects::extract_bare_from_ctx<effects::Effect::Alloc>(ctx));
        });
        if constexpr (std::is_void_v<given_t<Body>>) {
            ::foundation::linear::call_lent(static_cast<Body&&>(body), value_);
            holder_.release_by_caller();
        } else {
            given_t<Body> result = ::foundation::linear::call_lent(static_cast<Body&&>(body), value_);
            holder_.release_by_caller();
            return result;
        }
    }

    // Takes the lock for a fork, with no body, and keeps it past the return
    // (the fork).  The prepare hook of the owner of the lock calls it, so no
    // section is open at the fork.  The wait has no bound, so the context owns
    // Div, and the wait lasts at most the longest section of a holder.  A sleep of
    // the wait keeps the outbox of the thread.  A flush takes no lock today (the waits of
    // foundation/alloc/Outbox.h), but the hooks of a fork hold locks past their return, so
    // a hook does no work of the heap.  Complexity: the wait for each earlier holder.
    template <SpinWaitCtx CtxT>
    void hold_for_fork(CtxT const& ctx, detail::LockedForkKey /*key*/) noexcept {
        static_cast<void>(ctx);
        refuse_holder_();
        claim_with_no_bound_([]() noexcept {
            return os::KeepsOutbox{"the hooks of a fork hold locks, so a hook does no work of the heap"};
        });
    }

    // Gives back the lock that hold_for_fork took (the fork): the parent hook
    // after the fork, and the child hook, whose thread holds the claim of the
    // forking thread.  A thread that does not hold the lock ends the process
    // (the claim cell).  Complexity: one release store.
    void give_after_fork(detail::LockedForkKey /*key*/) noexcept { holder_.release_by_caller(); }
};

}  // namespace foundation
