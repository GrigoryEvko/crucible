#pragma once

// The gates: a bare lock for each wait strategy a gate supports, and the
// witnessed gate over it, whose acquisition costs a context that the strategy
// admits and that holds no gate of a deeper level.
//
// The bare lock and the witnessed gate live in one header, because the
// witnessed gate embeds the bare lock and nothing else has a use for it.
//
// Design notes:
//
//  1. The door is the one way in and the one way out.  with and try_with take
//     the gate, call the body of the caller, and give the gate back.  lock(),
//     try_lock() and unlock() are private.  The door takes a context, and its
//     clause states which contexts may wait on the gate.  A gate with a public
//     bypass beside it is not a gate.  No guard object holds a gate: a guard
//     leaves the outer context in scope beside it, so the next gate in that
//     scope would read no level (design note 8).
//
//  2. The context rule is read off the wait strategy, and WaitLattice
//     splits the strategies at the kernel.  A spin wait stays in user
//     space and burns the waiter's core for as long as the holder takes.
//     The waiter has no exit until the holder releases, so a spin gate
//     requires a context that owns Effect::Div, and the hot path, which
//     owns no Div, cannot take one.  A spin gate refuses a context that
//     owns IO or Block: each of the two lets the holder make a system call
//     or sleep inside a section that another thread spins on.  A kernel wait
//     puts the waiter to sleep until the holder releases, so a blocking
//     gate requires a context that owns Effect::Block: waiting on the gate
//     is a block.  The row of that context also admits the row of the futex
//     call, and the door mints the key of the call from it (fixy/os/Futex.h).
//     The lock takes the key, and the hold keeps it for the release, which
//     can wake a waiter.  Background work that needs mutual exclusion takes
//     the blocking gate.
//
//  3. No release is public.  The door releases after the body, through a
//     hold of the bare lock (LockHold) that only a gate door builds, and
//     only after an acquisition.  So each acquisition has one release, by its
//     holder.  A hold neither copies nor moves.
//
//  4. The spin wait reads the flag and spins while the flag is set, and
//     tries the exchange only when a read finds the flag clear.  A wait
//     that does the exchange at each turn takes the cache line in
//     exclusive state at each turn, away from the holder.  The turns
//     between two reads back off, as the strategy BoundedSpin states, with
//     the back-off of foundation/os/WaitEngine.h.  The spin never yields,
//     because sched_yield is a system call, and the context rule of design
//     note 2 keeps the holder out of the kernel as well.
//
//  5. There is no unwitnessed door, and no accessor hands the bare lock out
//     of the witnessed one.  Either one locks the gate with no context that
//     holds its level, and the order is the discipline this header exists to
//     impose.  The bare locks are here, spelled Unwitnessed so that choosing
//     one reads as the choice it is.  Their lock and unlock are private, so
//     no code outside this header takes a bare lock.  A class that
//     serializes its own members holds them in a Locked (design note 7),
//     which owns them.
//
//  6. One template, Gate<Tag, W, Level>, carries the witnessing for every
//     strategy, so the spin gate and the blocking gate cannot drift apart.
//     SpinLock and BlockingLock name its two instances.  A strategy that no
//     bare lock implements is refused when the gate is named.  The door of a
//     Gate takes a Permission of its tag as well.
//
//  7. A gate holds no data, so a member beside a gate can still be read with
//     no door.  Locked<T, Tag, W, Level> owns its data: it holds the bare lock
//     of W and one T, both private, and it lends the T only to a body inside
//     the lock, under the context rule of design note 2.  The result of a
//     body borrows only from calls, so no reference to the T leaves the lock through
//     the return.  Code that guards data takes Locked.
//
//       locked.with(ctx, body)       takes the lock, lends T& to body, and
//                                    gives the lock back
//       locked.try_with(ctx, body)   the same when the lock is free, and no
//                                    value when another holder has it
//
//     A const Locked lends T const&.  What stays open, as for each frame
//     door (foundation/core/Frame.h): a body can store a borrow of the T in
//     an object outside the lock through a capture by reference, in a type
//     that names no brand.  Poisoning is not necessary, because a fatal ends
//     the process and no code unwinds out of a body.
//
//  8. Each gate has a level as its last template argument, with no default:
//     a value of the enum GateLevel of a layer (the level of a gate of
//     foundation/effects/Ctx.h).  A door admits a context only when each
//     gate that the context holds has a level below the level of the gate
//     (CtxMayTake), and it gives its body the held context
//     (LockedCtx<CtxT, Level>): the context of the caller, which holds the
//     level of this gate.  So a body takes gates only in the order of their
//     levels, a second lock of one gate does not compile, and no two threads
//     wait on each other in a cycle.  A body that takes two arguments gets
//     the held context and the data, and a body that takes the data alone
//     gets no context.  A body reaches no context that can take a gate
//     (ReachesNoGateContext), so the next gate in a body reads the held
//     context and its level.  What stays open: a body that names a context
//     of static storage duration, such as the context of a test file, or that
//     mints a context of its own, takes a gate with no level.  A second take
//     of the gate that the thread holds then never ends, because no door
//     compares the holder with the caller: the compare would add about a
//     third to an uncontended pair.  foundation/Locked.h has that compare.
//     Code that ships mints a context that can take a gate only through
//     foundation::effects::host::InitOwner and BackgroundOwner.  The rule
//     owners refuses a use of the two doors outside the entry points that
//     utils/ledgers/owners.txt admits.  None of these entry points runs in
//     the body of a gate, and a body of a gate calls none of them.

#include <fixy/os/Futex.h>
#include <fixy/os/SpinBudget.h>
#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/algebra/lattices/HotPathLattice.h>
#include <foundation/algebra/lattices/WaitLattice.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Record.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/diag/RowHash.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>
#include <foundation/permissions/Permission.h>
#include <foundation/reflect/Members.h>

#include <cstdint>
#include <meta>
#include <type_traits>

// The claims the carriers in this header make that no lattice grades.
// foundation/diag/RowHash.h folds each identity, so every carrier here
// takes a cache slot of its own rather than the zero a bare payload has.
namespace fixy::row_discipline {
struct spin_lock;
struct blocking_lock;
struct spin_locked;
struct blocking_locked;
}  // namespace fixy::row_discipline

namespace fixy {

// The levels of the gates of the fixy layer (the level of a gate of
// foundation/effects/Ctx.h).  No gate of fixy exists, so the enum names no
// level, and a test names a level by its value.
enum class GateLevel : std::uint8_t {
};

}  // namespace fixy

namespace fixy::spin {

namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

using cache_tier_t = ::foundation::algebra::lattices::HotPathTier;
using ::foundation::algebra::lattices::WaitLattice;
using ::foundation::algebra::lattices::WaitStrategy;
using ::foundation::effects::IsGateLevel;

// True for a wait that enters the kernel or the scheduler.  WaitLattice
// orders the strategies by cost, and the three lowest are the ones that
// sleep; AcquireWait is the highest of them.
[[nodiscard]] consteval bool waits_in_kernel(WaitStrategy strategy) noexcept {
    return WaitLattice::leq(strategy, WaitStrategy::AcquireWait);
}

// The friends of the bare locks: only these take or give back a bare lock.
template <typename Tag, WaitStrategy Strategy, IsGateLevel auto Level>
class Gate;
template <::foundation::linear::HoldsNoLinearValue T, typename Tag, WaitStrategy Strategy, IsGateLevel auto Level>
class Locked;
template <class Lock>
class LockHold;

// The alignment lives on each primitive rather than at each embedding
// field, so a lock placed in an array or next to another lock is isolated
// without the embedding site having to remember it.
//
// Every acquisition through a bare lock is unwitnessed: it proves no
// ownership of the data the lock protects, and it holds no level.  The gates
// below are the types production code names.

// A test-and-test-and-set lock that spins.
class alignas(64) UnwitnessedSpinLock {
public:
    static constexpr WaitStrategy wait_strategy = WaitStrategy::BoundedSpin;

    // The key that a hold of the lock keeps for the release.  A spin lock
    // makes no system call, so its key is Unit.
    using key_type = ::foundation::core::Unit;

    constexpr UnwitnessedSpinLock() noexcept = default;

    UnwitnessedSpinLock(const UnwitnessedSpinLock&) =
        delete("a lock is an identity; copying one would make two gates over one region");
    UnwitnessedSpinLock& operator=(const UnwitnessedSpinLock&) =
        delete("a lock is an identity; copying one would make two gates over one region");
    UnwitnessedSpinLock(UnwitnessedSpinLock&&) =
        delete("a lock is an identity; moving one would leave a waiter spinning on the old address");
    UnwitnessedSpinLock& operator=(UnwitnessedSpinLock&&) =
        delete("a lock is an identity; moving one would leave a waiter spinning on the old address");

private:
    template <typename, WaitStrategy, IsGateLevel auto>
    friend class Gate;
    template <::foundation::linear::HoldsNoLinearValue, typename, WaitStrategy, IsGateLevel auto>
    friend class Locked;
    template <class>
    friend class LockHold;

    // The waiter reads the flag and spins while it is set, so the cache
    // line stays shared while the holder runs.  Only a read that finds
    // the flag clear is followed by the exchange, which takes the line
    // in exclusive state.  An exchange at each turn takes the line away
    // from the holder at each turn, and the holder then pays a miss to
    // release.  The turns between two reads double from one up to
    // kMostBackOffTurns, the back-off of foundation/os/WaitEngine.h that
    // the strategy BoundedSpin names.  The wait does not yield, because
    // sched_yield is a system call and a spin gate is a hot-path gate.  A
    // holder that loses its core keeps its waiters spinning until it runs
    // again.  Work that can lose its core in the section takes the
    // blocking lock.
    void lock(key_type /*key*/) noexcept {
        auto const try_claim = [this]() noexcept { return !is_held_.exchange_acq_rel(true); };
        auto const is_free = [this]() noexcept { return !is_held_.load_acquire(); };
        ::foundation::os::WaitEngine::claim_with_back_off(::foundation::os::SpinSite::spin_gate, try_claim, is_free);
    }

    [[nodiscard]] bool try_lock() noexcept { return !is_held_.exchange_acq_rel(true); }

    void unlock(key_type /*key*/) noexcept { is_held_.store_release(false); }

    ::foundation::core::Atomic<bool> is_held_{false};
};

// A lock whose waiter spins for kShortSpin and then sleeps on a futex until
// the holder releases (lock_contended_).  The state word is the three-state
// mutex from Drepper's "Futexes Are Tricky": free, held with no waiter, and
// held with a waiter that the release must wake.  An uncontended acquisition
// and release cost one
// compare-exchange and one exchange, and no system call.  The sleep and
// the wake go through the futex door of fixy/os/Futex.h, with the key of the
// futex call that the gate door minted.  Its gate is the blocking gate below,
// which asks for a context that owns Block and admits the futex call.
class alignas(64) UnwitnessedBlockingLock {
public:
    static constexpr WaitStrategy wait_strategy = WaitStrategy::AcquireWait;

    // The key that a hold of the lock keeps for the release, which can wake a
    // waiter.
    using key_type = ::fixy::futex::FutexKey;

    constexpr UnwitnessedBlockingLock() noexcept = default;

    UnwitnessedBlockingLock(const UnwitnessedBlockingLock&) =
        delete("a lock is an identity; copying one would make two gates over one region");
    UnwitnessedBlockingLock& operator=(const UnwitnessedBlockingLock&) =
        delete("a lock is an identity; copying one would make two gates over one region");
    UnwitnessedBlockingLock(UnwitnessedBlockingLock&&) =
        delete("a lock is an identity; moving one would leave a waiter asleep on the old address");
    UnwitnessedBlockingLock& operator=(UnwitnessedBlockingLock&&) =
        delete("a lock is an identity; moving one would leave a waiter asleep on the old address");

private:
    template <typename, WaitStrategy, IsGateLevel auto>
    friend class Gate;
    template <::foundation::linear::HoldsNoLinearValue, typename, WaitStrategy, IsGateLevel auto>
    friend class Locked;
    template <class>
    friend class LockHold;

    // Takes the lock for a gate door with a context.  A wait that sleeps
    // first posts the open envelopes of the heap of the thread, so no remote
    // free waits in its outbox while it sleeps (foundation/alloc/Outbox.h).
    void lock(key_type key, ::foundation::effects::cap::Alloc alloc) noexcept {
        if (state_.cas_acq_rel(kFree, kHeld).is_ok()) return;
        auto const before_sleep = [alloc]() noexcept {
            ::foundation::alloc::OutboxFlushed const flushed = ::foundation::alloc::flush_thread_outbox(alloc);
            static_cast<void>(flushed);
        };
        lock_contended_(key, before_sleep);
    }

    // Takes the lock for the owner door with no context
    // (with_at_owner_start_or_end), which has no tag of Alloc for a flush.
    // That door runs at the start or the end of its owner.
    void lock(key_type key) noexcept {
        if (state_.cas_acq_rel(kFree, kHeld).is_ok()) return;
        auto const before_sleep = []() noexcept {};
        lock_contended_(key, before_sleep);
    }

    [[nodiscard]] bool try_lock() noexcept { return state_.cas_acq_rel(kFree, kHeld).is_ok(); }

    void unlock(key_type key) noexcept {
        if (state_.exchange_acq_rel(kFree) == kContended) {
            wake_one_waiter_(key);
        }
    }

    static constexpr std::uint32_t kFree = 0;
    static constexpr std::uint32_t kHeld = 1;
    static constexpr std::uint32_t kContended = 2;

    // The contended path first spins for kShortSpin of foundation/os/WaitBudget.h
    // on the engine of foundation/os/WaitEngine.h, about one wake cost, because a
    // longer spin behind a holder that lost its core buys nothing.  The spin reads
    // the word, and it takes the lock with a compare-exchange only when a read
    // finds the word free.  A holder of a short section thus gives the lock
    // to a waiter with no system call on either side.  A read that finds the
    // word contended ends the spin at once: a sleeper waits, so the spinner
    // queues behind it in the futex and takes no lock ahead of it.  A release
    // leaves the word free when it wakes a sleeper, so a spinner that reads
    // free at that moment can still take the lock first.  The woken sleeper
    // then marks the word contended again and sleeps once more.  After the
    // spin, the path runs before_sleep, and then marks the word contended
    // with an exchange before each sleep, so the holder's release knows to
    // wake a waiter.  The loop ends when an exchange finds the word free: the
    // thread then holds the lock, and the word stays contended, because
    // another waiter may still sleep.  Each end of a sleep reads the word
    // again with the exchange, so the way that the sleep ended does not
    // matter.  The word is a cell of this lock, so the kernel can refuse a
    // sleep only for a broken process.
    template <class BeforeSleep>
    [[gnu::cold, gnu::noinline]] void lock_contended_(key_type key, BeforeSleep& before_sleep) noexcept {
        bool is_taken = false;
        auto const takes_a_free_lock = [this, &is_taken]() noexcept {
            std::uint32_t const seen = state_.load_acquire();
            if (seen == kFree) is_taken = state_.cas_acq_rel(kFree, kHeld).is_ok();
            return is_taken || seen == kContended;
        };
        auto const ends_the_spin = []() noexcept { return ::foundation::os::ParkOutcome::gave_up; };
        static_cast<void>(::foundation::os::WaitEngine::spin_then_park(
            ::foundation::os::detail::process_wait_facts.read_stated_budget(::foundation::os::kShortSpin),
            takes_a_free_lock, ends_the_spin));
        if (is_taken) return;
        before_sleep();
        std::uint32_t observed = state_.exchange_acq_rel(kContended);
        while (observed != kFree) {
            static_cast<void>(sleeps_.fetch_add_acq_rel(1U));
            static_cast<void>(::fixy::futex::detail::wait_on(key, state_, kContended, ::foundation::core::none)
                                  .expect("the kernel refused the futex wait of a blocking lock on its own word"));
            observed = state_.exchange_acq_rel(kContended);
        }
    }

    [[gnu::cold, gnu::noinline]] void wake_one_waiter_(key_type key) noexcept {
        static_cast<void>(::fixy::futex::detail::wake_waiters(key, state_, 1)
                              .expect("the kernel refused the futex wake of a blocking lock on its own word"));
    }

    // The futex sleeps of the waiters, for a test (count_sleeps_for_test of
    // Locked).  Each waiter adds one before each sleep, and only the
    // contended path writes it, so the hot path pays no add.
    [[nodiscard]] std::uint32_t count_sleeps_() const noexcept { return sleeps_.load_acquire(); }

    ::fixy::futex::FutexWord state_{kFree};
    ::foundation::core::Atomic<std::uint32_t> sleeps_{0};
};

// The hold of a bare lock that a gate door took: its end gives the lock back
// (design note 3).  Only a gate door builds one, after it took the lock, so
// each acquisition has one release, by its holder.  The hold keeps the key of
// the door for the release.  The key is an empty class, so the hold is one
// reference.
template <class Lock>
class [[nodiscard]] LockHold {
public:
    LockHold(const LockHold&) = delete("a hold is the one holder of its lock: a copy would give the lock back two "
                                       "times");
    LockHold& operator=(const LockHold&) = delete("a hold holds one lock for its life");
    LockHold(LockHold&&) = delete("a hold gives its lock back at the end of its scope: a moved hold would give the "
                                  "lock back two times");
    LockHold& operator=(LockHold&&) = delete("a hold holds one lock for its life");

    ~LockHold() noexcept { lock_.unlock(key_); }

private:
    template <typename, WaitStrategy, IsGateLevel auto>
    friend class Gate;
    template <::foundation::linear::HoldsNoLinearValue, typename, WaitStrategy, IsGateLevel auto>
    friend class Locked;

    // The hold of a lock that the gate door took with the key.
    constexpr LockHold(Lock& lock, typename Lock::key_type key) noexcept : lock_{lock}, key_{key} {}

    Lock& lock_;
    [[no_unique_address]] typename Lock::key_type key_;
};

namespace detail {

// The key of futex of the door of a blocking Locked that has no context
// (with_at_owner_start_or_end).  Only Locked calls it.  GrantKey of
// fixy/os/GrantKey.h names this class as a friend, and the class makes only
// the key of futex.  No object of the class exists.
class OwnerDoorFutexKey final : ::foundation::NoObject<OwnerDoorFutexKey> {
    template <::foundation::linear::HoldsNoLinearValue, typename, WaitStrategy, IsGateLevel auto>
    friend class ::fixy::spin::Locked;

    [[nodiscard]] static constexpr ::fixy::futex::FutexKey make_() noexcept { return ::fixy::futex::FutexKey{}; }
};

// The key that a gate door takes its bare lock with: the key of futex from
// the context for a blocking lock, and Unit for a spin lock.
template <class Lock, typename CtxT>
[[nodiscard]] constexpr typename Lock::key_type lock_key_(CtxT const& ctx) noexcept {
    if constexpr (waits_in_kernel(Lock::wait_strategy)) {
        return ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx);
    } else {
        return ::foundation::core::Unit{};
    }
}

}  // namespace detail

namespace detail {

// The bare lock that implements each strategy a gate supports.  There is
// no primary definition, so naming a gate for any other strategy is an
// incomplete-type error rather than a gate with no lock inside.
template <WaitStrategy Strategy>
struct gate_substrate;

template <>
struct gate_substrate<WaitStrategy::BoundedSpin> {
    using type = UnwitnessedSpinLock;
    using lock_discipline = ::fixy::row_discipline::spin_lock;
};

template <>
struct gate_substrate<WaitStrategy::AcquireWait> {
    using type = UnwitnessedBlockingLock;
    using lock_discipline = ::fixy::row_discipline::blocking_lock;
};

}  // namespace detail

// A context that may wait on a spin gate: one that owns Div, because the
// wait has no exit until the release, and owns neither IO nor Block.  Each
// of the two lets the holder make a system call or sleep inside the
// section, and the waiters spin for all of it.  A context that owns IO
// takes the blocking gate, or narrows its row before it takes the spin
// gate.
template <typename CtxT>
concept CtxMayAcquireSpin = eff::IsCtx<CtxT> && eff::CtxOwnsCapability<CtxT, eff::Effect::Div>
                         && !eff::CtxOwnsAnyOf<CtxT, eff::Effect::IO, eff::Effect::Block>;

// A context that may wait on a blocking gate: one that may use the futex door
// (CtxMayUseFutex of fixy/os/Futex.h), so the door mints the key of the futex
// call from it, and that owns Alloc, because a wait that sleeps posts the
// outbox of the heap of the thread first (foundation/alloc/Outbox.h).
template <typename CtxT>
concept CtxMayBlock = ::fixy::futex::CtxMayUseFutex<CtxT> && eff::CtxOwnsCapability<CtxT, eff::Effect::Alloc>;

// The rule of design note 2, one clause for both strategies.
// A strategy on either side of the kernel split picks its rule, so the
// clause has no case to forget.
template <typename CtxT, WaitStrategy Strategy>
concept CtxMayAcquire =
    (waits_in_kernel(Strategy) && CtxMayBlock<CtxT>) || (!waits_in_kernel(Strategy) && CtxMayAcquireSpin<CtxT>);

// The context that a gate door gives its body (design note 8): the context of
// the caller, which holds the level of the gate.
template <class CtxT, auto Level>
using LockedCtx = eff::held_context_t<CtxT, Level>;

// The rule of design note 8: the context may wait on the gate, and each gate
// that it holds has a level below Level.
template <typename CtxT, WaitStrategy Strategy, auto Level>
concept CtxMayTake = CtxMayAcquire<CtxT, Strategy> && eff::CtxMayHoldLevel<CtxT, Level>;

// A context that may wait on the gate and holds a gate of the level Level or
// of a deeper one: the order twin of a door binds to it.
template <typename CtxT, WaitStrategy Strategy, auto Level>
concept CtxTakesOutOfOrder = CtxMayAcquire<CtxT, Strategy> && !eff::CtxHoldsBelow<CtxT, Level>;

// The reason of the order twin of a gate door.
#define CRUCIBLE_GATE_ORDER_REFUSAL                                                                                  \
    "the context holds a gate whose level is not below the level of this gate: a body takes gates only in the "      \
    "order of their levels (crucible, then fixy, then foundation, and the order of GateLevel inside a layer), so a " \
    "second lock of one gate, or a gate of a lower level after a deeper one, does not compile.  Take this gate "     \
    "before the other one, or give the inner gate a deeper level"

// The reason of the context twin of a gate door.
#define CRUCIBLE_GATE_CONTEXT_BODY_REFUSAL                                                                           \
    "a body of a gate reaches a context that can take a gate, so it could take the next gate with no level of this " \
    "one: take the held context that the door gives as the first parameter of the body, or capture a context "       \
    "narrowed with in_row to a row with no Block and no Div"

namespace detail {

// The predicate "a value of the root reaches a context that can take a gate"
// (design note 8), on the walk engine of foundation/core/TypeWalk.h.
//
// A hit is a context whose row holds Block or Div, a rostered source or a held
// source by value or behind a reference, a pointer or a borrow, and an erased
// object.  A context whose row holds neither atom is no hit, and the walk does
// not read its source: it lends no source (cap() of foundation/effects/Ctx.h)
// and takes no gate.  A source by value is a hit, because a context of any row
// builds from it.  A pointer to void hides what it names, so it is a hit, as
// in the walk of an erased object (foundation/core/Frame.h), apart from the
// own pointers of a class of the base that states names_data_bytes{}.
//
// What a node lists: a pointer gives its target, an array its element, and a
// class each base and each member, and a member by reference its referent.  A
// class that is not plain gives each type argument too, because it can hold a
// value of an argument in bytes of its own.  A plain class can hold a context
// by value, so the walk reads its members as well.
struct ReachesGateContext {
    static constexpr ::foundation::core::detail::WalkRegion reached = ::foundation::core::detail::WalkRegion::first;

    // True for an execution context, whose row tells if it can take a gate.
    [[nodiscard]] static consteval bool is_ctx_type_(std::meta::info type) {
        return std::meta::has_template_arguments(type) && std::meta::template_of(type) == ^^eff::Ctx;
    }

    // True for a source of a context that can take a gate.
    [[nodiscard]] static consteval bool is_gate_source_(std::meta::info type) {
        return eff::is_rostered_context(type) || eff::is_held_source(type);
    }

    // True for a context whose row holds Block or Div.
    [[nodiscard]] static consteval bool can_wait_(std::meta::info context) {
        std::meta::info const row = std::meta::dealias(
            ::foundation::reflect::member_named_in(context, std::meta::access_context::current(), "row_type"));
        return eff::row_contains(row, eff::Effect::Block) || eff::row_contains(row, eff::Effect::Div);
    }

    // A class with no part reaches nothing, unless it is a context or a
    // source itself.
    [[nodiscard]] consteval bool is_free(::foundation::core::detail::WalkNode const& node) const {
        return ::foundation::core::detail::is_class_or_union_(node.type) && node.may_read && !is_ctx_type_(node.type)
            && !is_gate_source_(node.type)
            && std::meta::is_convertible_type(std::meta::add_pointer(node.type),
                                              ^^::foundation::core::detail::NoPartTest);
    }

    [[nodiscard]] consteval bool visit(::foundation::core::detail::TypeWalk& walk,
                                       ::foundation::core::detail::WalkNode const& node) const {
        namespace core = ::foundation::core::detail;
        std::meta::info const type = node.type;
        if (std::meta::is_pointer_type(type)) {
            std::meta::info const target = std::meta::remove_pointer(type);
            if (std::meta::is_void_type(target)) return true;
            if (!std::meta::is_function_type(target)) walk.push_reached(target, reached);
            return false;
        }
        if (std::meta::is_array_type(type)) {
            walk.push_reached(std::meta::remove_all_extents(type), reached);
            return false;
        }
        if (!core::is_class_or_union_(type)) return false;
        if (is_ctx_type_(type)) return can_wait_(type);
        if (is_gate_source_(type)) return true;
        bool const is_closure = core::is_closure_class_(type);
        if (!is_closure && !(node.may_read && core::is_plain_class_(type))) {
            core::TypeParts const parts = walk.open(node);
            if (walk.is_stopped()) return true;
            core::PartRun const run = parts.run();
            for (std::size_t index = 0; index < parts.argument_count; ++index) {
                core::TypePart const part = run[index];
                if (!std::meta::is_function_type(part.type)) walk.push_reached(part.type, reached);
            }
        }
        core::HeldRun const held = walk.held_parts(node);
        if (walk.is_stopped()) return true;
        bool has_own_void_pointer = false;
        for (std::size_t index = 0; index < held.size(); ++index) {
            core::TypePart const part = held[index];
            if (part.has(core::PartFact::was_reference)) {
                walk.push_reached(part.type, reached);
                continue;
            }
            if (std::meta::is_pointer_type(part.type)
                && std::meta::is_void_type(std::meta::remove_pointer(part.type))) {
                has_own_void_pointer = true;
            } else {
                walk.push_held(part, reached);
            }
        }
        if (!has_own_void_pointer) return false;
        return is_closure || !std::meta::is_convertible_type(std::meta::add_pointer(type), ^^core::DataBytesTest);
    }
};

}  // namespace detail

// True when no value of Root reaches a context that can take a gate (design
// note 8).  A gate door asks it of its body, and Locked asks it of its data.
// The concept takes the type alone, so the compiler keeps one answer for each
// body type.  Complexity: linear in the distinct types that Root reaches, at
// compile time only.
template <class Root>
concept ReachesNoGateContext = ::foundation::core::detail::is_clear_named_root_<detail::ReachesGateContext>(
    ^^std::remove_cvref_t<Root>, ::foundation::core::detail::WalkRegion::first);

namespace detail {

// The arguments that a gate door gives its body.
template <class... Args>
struct BodyArgs final {};

// The arguments of a body of a gate door (design note 8): the held context
// and the data when the body takes the two, and the data alone else.
template <class Body, class Held, class... Data>
using gate_body_args_t = std::conditional_t<::foundation::linear::LentCall<Body&&, Held const&, Data&...>,
                                            BodyArgs<Held const&, Data&...>, BodyArgs<Data&...>>;

// The facts of a call of a body with the arguments of a gate door, as a lent
// call (LentCall of foundation/Linear.h), and the result of the call when the
// body takes them.  The result is a member template, so a body that the door
// refuses names no result when a test reads the facts.
template <class Body, class Args>
struct gate_body_call;

template <class Body, class... Args>
struct gate_body_call<Body, BodyArgs<Args...>> final : ::foundation::NoObject<gate_body_call<Body, BodyArgs<Args...>>> {
    static constexpr bool is_lent_call = ::foundation::linear::LentCall<Body&&, Args...>;
    static constexpr bool is_lent_nothrow_call = ::foundation::linear::LentNothrowCall<Body&&, Args...>;
    // No argument that the body writes can keep a borrow of a local of the body
    // (LentElement of foundation/core/CaptureStore.h).
    static constexpr bool keeps_no_borrow = ((std::is_const_v<std::remove_reference_t<Args>>
                                              || ::foundation::core::LentElement<std::remove_reference_t<Args>>)
                                             && ...);

    template <class Callee = Body&&>
    using result = ::foundation::linear::lent_result_t<Callee, Args...>;
};

// The call of a body with the arguments of its form (gate_body_args_t).
template <class Held, class Body, class... Data>
constexpr auto call_gate_body_(Held const& held, Body&& body, Data&... data) noexcept {
    if constexpr (::foundation::linear::LentCall<Body&&, Held const&, Data&...>) {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), held, data...);
    } else {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), data...);
    }
}

}  // namespace detail

// The result of a body of a gate door with the arguments Args.
template <class Body, class Args>
using gate_body_result_t = typename detail::gate_body_call<Body, Args>::template result<>;

// The value that a try of a gate door gives for a body: the result of the
// body, or Unit for a body that gives void.
template <class Body, class Args>
using gate_body_value_t = ::foundation::core::body_value_t<gate_body_result_t<Body, Args>>;

// A result that leaves the gate: void, or a value that borrows only from calls
// (BorrowsOnlyFromCalls of foundation/core/Choice.h) and fits a Record.
template <class Given>
concept LeavesTheGate =
    std::is_void_v<Given>
    || (::foundation::core::BorrowsOnlyFromCalls<Given> && ::foundation::core::RecordElement<std::remove_cv_t<Given>>);

// A body of a door that lends data with no wait, which gets Data&: it takes
// the data with no throw, its result leaves the door, and it passes the gates
// of a body (FrameGates of foundation/core/DoorGates.h): it holds no linear
// value by value, and it stores no borrow outside the frame of the door.  The
// shared lock of fixy/os/SharedLocked.h and the lease of a connection pool
// take such a body.  A borrow of the data that leaves the door in a capture
// names data that another holder writes after the door, so the caller would
// read it in a data race.
template <class Body, class Data>
concept LockedBody =
    ::foundation::core::LentElement<Data> && ::foundation::linear::LentNothrowCall<Body&&, Data&>
    && LeavesTheGate<::foundation::linear::lent_result_t<Body&&, Data&>> && ::foundation::core::FrameGates<Body>;

// A body of such a door whose result holds a borrow that is no loan of a call: the
// refused twin of the door binds to it.  A body that also holds a linear value binds
// to the linear twin alone, so one twin gives the refusal.
template <class Body, class Data>
concept LockedBorrowGivingBody =
    ::foundation::linear::HoldsNoLinearValue<Body> && ::foundation::linear::LentNothrowCall<Body&&, Data&>
    && !std::is_void_v<::foundation::linear::lent_result_t<Body&&, Data&>>
    && !::foundation::core::BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body&&, Data&>>;

// A body of such a door that holds a linear value by value (LinearBody of
// foundation/core/DoorGates.h): the refused twin of the door binds to it.
// The test reads no call, as the twin of call_lent does.
template <class Body, class Data>
concept LockedLinearBody = ::foundation::core::LinearBody<Body>;

// A body of such a door that stores a borrow outside the frame of the door
// (StoringBody of foundation/core/DoorGates.h): the store twin of the door
// binds to it.  A body with a refused result binds to the twin of the
// result, so one twin gives the refusal.  The twin reads the capture facts
// before the call, so it reads no call of an admitted body.
template <class Body, class Data>
concept LockedStoringBody =
    ::foundation::core::StoringElementOf<Body, Data> && ::foundation::linear::LentCall<Body&&, Data&>
    && (std::is_void_v<::foundation::linear::lent_result_t<Body&&, Data&>>
        || ::foundation::core::BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body&&, Data&>>);

// A body of a gate door with the arguments Args: it takes them with no throw,
// its result leaves the gate, it passes the gates of a body (FrameGates of
// foundation/core/DoorGates.h), and it reaches no context that can take a
// gate.  A borrow of the data that leaves the lock in a capture names data
// that another holder writes after the unlock, so the caller would read it in
// a data race.
template <class Body, class Args>
concept GateBody =
    detail::gate_body_call<Body, Args>::keeps_no_borrow && detail::gate_body_call<Body, Args>::is_lent_nothrow_call
    && LeavesTheGate<gate_body_result_t<Body, Args>> && ::foundation::core::FrameGates<Body>
    && ReachesNoGateContext<Body>;

// A body of a gate door whose result holds a borrow that is no loan of a call: the
// refused twin of the door binds to it.  A body that also holds a linear value binds
// to the linear twin alone, so one twin gives the refusal.
template <class Body, class Args>
concept GateBorrowGivingBody =
    ::foundation::linear::HoldsNoLinearValue<Body> && detail::gate_body_call<Body, Args>::is_lent_call
    && !std::is_void_v<gate_body_result_t<Body, Args>>
    && !::foundation::core::BorrowsOnlyFromCalls<gate_body_result_t<Body, Args>>;

// A body of a gate door that holds a linear value by value (LinearBody of
// foundation/core/DoorGates.h): the refused twin of the door binds to it.
// The test reads no call, as the twin of call_lent does.
template <class Body, class Args>
concept GateLinearBody = ::foundation::core::LinearBody<Body>;

// A body of a gate door that stores a borrow outside the frame of the lock
// (StoringBody of foundation/core/DoorGates.h): the store twin of the door
// binds to it.
template <class Body, class Args>
concept GateStoringBody =
    ::foundation::linear::HoldsNoLinearValue<Body>
    && (!::foundation::core::StoresNoBorrowOutside<Body> || !detail::gate_body_call<Body, Args>::keeps_no_borrow)
    && detail::gate_body_call<Body, Args>::is_lent_call
    && (std::is_void_v<gate_body_result_t<Body, Args>>
        || ::foundation::core::BorrowsOnlyFromCalls<gate_body_result_t<Body, Args>>);

// A body of a gate door that passes the gates of a body and reaches a context
// that can take a gate: the context twin of the door binds to it.
template <class Body, class Args>
concept GateContextBody = ::foundation::core::FrameGates<Body> && detail::gate_body_call<Body, Args>::is_lent_call
                       && (std::is_void_v<gate_body_result_t<Body, Args>>
                           || ::foundation::core::BorrowsOnlyFromCalls<gate_body_result_t<Body, Args>>)
                       && !ReachesNoGateContext<Body>;

// The gate that guards no data (design notes 1 and 6).  Its doors take a
// context, a Permission of the tag, and a body, which gets the held context
// or nothing.  The gate is keyed by its tag, and a permission of any instance
// of that tag witnesses the acquisition.
template <typename Tag, WaitStrategy Strategy, IsGateLevel auto Level>
class alignas(64) Gate {
    static_assert(perm::PermissionTag<Tag>, "fixy::spin::Gate<Tag, Strategy, Level>: Tag must satisfy the "
                                            "PermissionTag concept, that is an empty non-union class type. Typically "
                                            "an empty struct nested in the owning class.");

public:
    using tag_type = Tag;
    using substrate_t = typename detail::gate_substrate<Strategy>::type;
    using row_discipline = typename detail::gate_substrate<Strategy>::lock_discipline;
    using row_payload = ::foundation::diag::row_payloads<>;

    static constexpr WaitStrategy wait_strategy = Strategy;
    // A gate whose waiter sleeps belongs off the hot path.
    static constexpr cache_tier_t cache_tier = waits_in_kernel(Strategy) ? cache_tier_t::Cold : cache_tier_t::Hot;

    static_assert(substrate_t::wait_strategy == Strategy,
                  "fixy::spin::Gate: the bare lock a strategy names must implement that strategy.");

    constexpr Gate() noexcept = default;

    Gate(const Gate&) = delete("a gate is an identity; copying one would make two gates over one region");
    Gate& operator=(const Gate&) = delete("a gate is an identity; copying one would make two gates over one region");
    Gate(Gate&&) = delete("a gate is an identity; moving one would leave a waiter on the old address");
    Gate& operator=(Gate&&) = delete("a gate is an identity; moving one would leave a waiter on the old address");

    // Takes the gate, calls body with the held context or with nothing, gives
    // the gate back, and gives the result of body.  The proof is a
    // compile-time witness that the door does not read.  Complexity: the wait
    // for the gate, O(1), and the cost of body.
    template <typename CtxT, typename Brand, class Body>
        requires CtxMayTake<CtxT, Strategy, Level>
              && GateBody<Body, detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>>>
    constexpr auto with(CtxT const& ctx, perm::Permission<Tag, Brand>& /*proof*/, Body&& body) noexcept {
        LockedCtx<CtxT, Level> const held = eff::mint_held_context<Level>(ctx);
        auto const key = detail::lock_key_<substrate_t>(ctx);
        if constexpr (waits_in_kernel(Strategy)) {
            substrate_.lock(key, eff::extract_bare_from_ctx<eff::Effect::Alloc>(ctx));
        } else {
            substrate_.lock(key);
        }
        LockHold<substrate_t> const hold{substrate_, key};
        return detail::call_gate_body_(held, static_cast<Body&&>(body));
    }

    // with, when the gate is free: the value of body, or Unit for a body that
    // gives void.  No value when another holder has the gate, and then body
    // does not run.  Complexity: O(1), and the cost of body.
    template <typename CtxT, typename Brand, class Body>
        requires CtxMayTake<CtxT, Strategy, Level>
              && GateBody<Body, detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>>>
    [[nodiscard]] constexpr ::foundation::core::Option<
        gate_body_value_t<Body, detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>>>>
    try_with(CtxT const& ctx, perm::Permission<Tag, Brand>& /*proof*/, Body&& body) noexcept {
        using Given = gate_body_result_t<Body, detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>>>;
        using Value = ::foundation::core::body_value_t<Given>;
        LockedCtx<CtxT, Level> const held = eff::mint_held_context<Level>(ctx);
        if (!substrate_.try_lock()) {
            return ::foundation::core::Option<Value>{::foundation::core::none};
        }
        LockHold<substrate_t> const hold{substrate_, detail::lock_key_<substrate_t>(ctx)};
        if constexpr (std::is_void_v<Given>) {
            detail::call_gate_body_(held, static_cast<Body&&>(body));
            return ::foundation::core::Option<Value>::some(::foundation::core::Unit{});
        } else {
            return ::foundation::core::Option<Value>::some(detail::call_gate_body_(held, static_cast<Body&&>(body)));
        }
    }

    // A context that holds a gate of this level or of a deeper one binds to
    // these overloads, so the refusal gives its reason (design note 8).
    template <typename CtxT, typename Brand, class Body>
        requires CtxTakesOutOfOrder<CtxT, Strategy, Level>
    void with(CtxT const& ctx, perm::Permission<Tag, Brand>& proof, Body&& body) = delete(CRUCIBLE_GATE_ORDER_REFUSAL);
    template <typename CtxT, typename Brand, class Body>
        requires CtxTakesOutOfOrder<CtxT, Strategy, Level>
    void try_with(CtxT const& ctx, perm::Permission<Tag, Brand>& proof,
                  Body&& body) = delete(CRUCIBLE_GATE_ORDER_REFUSAL);

    // A body whose result does not leave the gate, that holds a linear value by value,
    // that stores a borrow outside the frame, or that reaches a context that
    // can take a gate binds to these overloads, so the refusal gives its
    // reason.
    template <typename CtxT, typename Brand, class Body>
        requires CtxMayTake<CtxT, Strategy, Level>
                  && GateBorrowGivingBody<Body, detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>>>
    void with(CtxT const& ctx, perm::Permission<Tag, Brand>& proof,
              Body&& body) = delete("the result of a body of a gate leaves the gate, so it holds no reference and no "
                                    "address: " CRUCIBLE_RESULT_ADVICE);
    template <typename CtxT, typename Brand, class Body>
        requires CtxMayTake<CtxT, Strategy, Level>
                  && GateLinearBody<Body, detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>>>
    void with(CtxT const& ctx, perm::Permission<Tag, Brand>& proof, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <typename CtxT, typename Brand, class Body>
        requires CtxMayTake<CtxT, Strategy, Level>
                  && GateStoringBody<Body, detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>>>
    void with(CtxT const& ctx, perm::Permission<Tag, Brand>& proof,
              Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <typename CtxT, typename Brand, class Body>
        requires CtxMayTake<CtxT, Strategy, Level>
                  && GateContextBody<Body, detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>>>
    void with(CtxT const& ctx, perm::Permission<Tag, Brand>& proof,
              Body&& body) = delete(CRUCIBLE_GATE_CONTEXT_BODY_REFUSAL);

    // The same four refusals for the try.
    template <typename CtxT, typename Brand, class Body>
        requires CtxMayTake<CtxT, Strategy, Level>
                  && GateBorrowGivingBody<Body, detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>>>
    void try_with(CtxT const& ctx, perm::Permission<Tag, Brand>& proof,
                  Body&& body) = delete("the result of a body of a gate leaves the gate, so it holds no reference "
                                        "and no address: " CRUCIBLE_RESULT_ADVICE);
    template <typename CtxT, typename Brand, class Body>
        requires CtxMayTake<CtxT, Strategy, Level>
                  && GateLinearBody<Body, detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>>>
    void try_with(CtxT const& ctx, perm::Permission<Tag, Brand>& proof,
                  Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <typename CtxT, typename Brand, class Body>
        requires CtxMayTake<CtxT, Strategy, Level>
                  && GateStoringBody<Body, detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>>>
    void try_with(CtxT const& ctx, perm::Permission<Tag, Brand>& proof,
                  Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <typename CtxT, typename Brand, class Body>
        requires CtxMayTake<CtxT, Strategy, Level>
                  && GateContextBody<Body, detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>>>
    void try_with(CtxT const& ctx, perm::Permission<Tag, Brand>& proof,
                  Body&& body) = delete(CRUCIBLE_GATE_CONTEXT_BODY_REFUSAL);

private:
    [[no_unique_address]] substrate_t substrate_{};
};

template <typename Tag, IsGateLevel auto Level>
using SpinLock = Gate<Tag, WaitStrategy::BoundedSpin, Level>;

template <typename Tag, IsGateLevel auto Level>
using BlockingLock = Gate<Tag, WaitStrategy::AcquireWait, Level>;

// The mark of a tag whose Locked has the door with no context
// (with_at_owner_start_or_end of Locked): the tag states
//   using start_or_end_owner = ::fixy::spin::StartOrEndOwner<Owner>;
// and Owner is the one friend of the door.
template <class Owner>
struct StartOrEndOwner final {
    using owner_type = Owner;
};

namespace detail {

// The class that a tag of a Locked names through its mark, or no class.  Only
// that class calls the door of the lock with no context.
struct NoStartOrEndOwner final {};

template <class Mark>
struct owner_of_mark {
    using type = NoStartOrEndOwner;
};
template <class Owner>
struct owner_of_mark<StartOrEndOwner<Owner>> {
    using type = Owner;
};

template <typename Tag>
struct start_or_end_owner {
    using type = NoStartOrEndOwner;
};
template <typename Tag>
    requires requires { typename Tag::start_or_end_owner; }
struct start_or_end_owner<Tag> {
    using type = typename owner_of_mark<typename Tag::start_or_end_owner>::type;
};

}  // namespace detail

// A lock that owns its data (design note 7): the bare lock of the strategy and
// one T, both private.  The tag names the data, as the tag of a gate does.  A
// lock holds no linear value (HoldsNoLinearValue), because a linear value in a
// lock leaves no owner that must consume it.  The data reaches no context
// that can take a gate, because a body that gets the data would take the next
// gate with that context and no level.
template <::foundation::linear::HoldsNoLinearValue T, typename Tag, WaitStrategy Strategy, IsGateLevel auto Level>
class alignas(64) Locked {
    static_assert(perm::PermissionTag<Tag>, "fixy::spin::Locked<T, Tag, Strategy, Level>: Tag must satisfy the "
                                            "PermissionTag concept, that is an empty non-union class type, such as "
                                            "an empty struct nested in the owning class.");
    static_assert(ReachesNoGateContext<T>, "fixy::spin::Locked<T, Tag, Strategy, Level>: the data reaches a context "
                                           "that can take a gate, so a body would take the next gate with no level "
                                           "of this lock: keep the context outside the data");

    using substrate_t = typename detail::gate_substrate<Strategy>::type;

    template <class CtxT, class Data, class Body>
    using args_t = detail::gate_body_args_t<Body, LockedCtx<CtxT, Level>, Data>;

public:
    using value_type = T;
    using tag_type = Tag;
    using row_discipline = std::conditional_t<waits_in_kernel(Strategy), ::fixy::row_discipline::blocking_locked,
                                              ::fixy::row_discipline::spin_locked>;
    using row_payload = T;

    static constexpr WaitStrategy wait_strategy = Strategy;
    // A lock whose waiter sleeps belongs off the hot path.
    static constexpr cache_tier_t cache_tier = waits_in_kernel(Strategy) ? cache_tier_t::Cold : cache_tier_t::Hot;

    // The T that the arguments build.
    template <class... Args>
        requires std::is_nothrow_constructible_v<T, Args&&...>
    explicit constexpr Locked(Args&&... args) noexcept : data_(static_cast<Args&&>(args)...) {}

    Locked(const Locked&) = delete("a lock is an identity; copying one would make two locks over one value");
    Locked& operator=(const Locked&) = delete("a lock is an identity; copying one would make two locks over one value");
    Locked(Locked&&) = delete("a lock is an identity; moving one would leave a waiter on the old address");
    Locked& operator=(Locked&&) = delete("a lock is an identity; moving one would leave a waiter on the old address");
    ~Locked() = default;

    // Takes the lock, lends T& to body (with the held context first, when
    // body takes two arguments), gives the lock back, and gives the result of
    // body.  A const Locked lends T const&.  Complexity: the wait for the
    // lock, O(1), and the cost of body.
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateBody<Body, args_t<CtxT, T, Body>>
    constexpr auto with(CtxT const& ctx, Body&& body) & noexcept {
        LockedCtx<CtxT, Level> const held = eff::mint_held_context<Level>(ctx);
        auto const key = detail::lock_key_<substrate_t>(ctx);
        take_with_(key, ctx);
        LockHold<substrate_t> const hold{substrate_, key};
        return detail::call_gate_body_(held, static_cast<Body&&>(body), data_);
    }
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateBody<Body, args_t<CtxT, T const, Body>>
    constexpr auto with(CtxT const& ctx, Body&& body) const& noexcept {
        LockedCtx<CtxT, Level> const held = eff::mint_held_context<Level>(ctx);
        auto const key = detail::lock_key_<substrate_t>(ctx);
        take_with_(key, ctx);
        LockHold<substrate_t> const hold{substrate_, key};
        T const& data = data_;
        return detail::call_gate_body_(held, static_cast<Body&&>(body), data);
    }

    // with, when the lock is free: the value of body, or Unit for a body that
    // gives void.  No value when another holder has the lock, and then body
    // does not run.  Complexity: O(1), and the cost of body.
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateBody<Body, args_t<CtxT, T, Body>>
    [[nodiscard]] constexpr ::foundation::core::Option<gate_body_value_t<Body, args_t<CtxT, T, Body>>>
    try_with(CtxT const& ctx, Body&& body) & noexcept {
        LockedCtx<CtxT, Level> const held = eff::mint_held_context<Level>(ctx);
        return try_lend_(substrate_, detail::lock_key_<substrate_t>(ctx), held, data_, static_cast<Body&&>(body));
    }
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateBody<Body, args_t<CtxT, T const, Body>>
    [[nodiscard]] constexpr ::foundation::core::Option<gate_body_value_t<Body, args_t<CtxT, T const, Body>>>
    try_with(CtxT const& ctx, Body&& body) const& noexcept {
        LockedCtx<CtxT, Level> const held = eff::mint_held_context<Level>(ctx);
        T const& data = data_;
        return try_lend_(substrate_, detail::lock_key_<substrate_t>(ctx), held, data, static_cast<Body&&>(body));
    }

    // A context that holds a gate of this level or of a deeper one binds to
    // these overloads, so the refusal gives its reason (design note 8).
    template <typename CtxT, class Body>
        requires CtxTakesOutOfOrder<CtxT, Strategy, Level>
    void with(CtxT const& ctx, Body&& body) const& = delete(CRUCIBLE_GATE_ORDER_REFUSAL);
    template <typename CtxT, class Body>
        requires CtxTakesOutOfOrder<CtxT, Strategy, Level>
    void try_with(CtxT const& ctx, Body&& body) const& = delete(CRUCIBLE_GATE_ORDER_REFUSAL);

    // A body whose result does not leave the gate, that holds a linear value by value,
    // that stores a borrow outside the frame, or that reaches a context that
    // can take a gate binds to these overloads, so the refusal gives its
    // reason.
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateBorrowGivingBody<Body, args_t<CtxT, T, Body>>
    void with(CtxT const& ctx, Body&& body) & = delete("the result of a body of a lock leaves the lock, so it holds no "
                                                       "reference and no address: " CRUCIBLE_RESULT_ADVICE);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateLinearBody<Body, args_t<CtxT, T, Body>>
    void with(CtxT const& ctx, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateStoringBody<Body, args_t<CtxT, T, Body>>
    void with(CtxT const& ctx, Body&& body) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateContextBody<Body, args_t<CtxT, T, Body>>
    void with(CtxT const& ctx, Body&& body) & = delete(CRUCIBLE_GATE_CONTEXT_BODY_REFUSAL);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateBorrowGivingBody<Body, args_t<CtxT, T const, Body>>
    void with(CtxT const& ctx,
              Body&& body) const& = delete("the result of a body of a lock leaves the lock, so it holds "
                                           "no reference and no address: " CRUCIBLE_RESULT_ADVICE);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateLinearBody<Body, args_t<CtxT, T const, Body>>
    void with(CtxT const& ctx, Body&& body) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateStoringBody<Body, args_t<CtxT, T const, Body>>
    void with(CtxT const& ctx, Body&& body) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateContextBody<Body, args_t<CtxT, T const, Body>>
    void with(CtxT const& ctx, Body&& body) const& = delete(CRUCIBLE_GATE_CONTEXT_BODY_REFUSAL);

    // The same eight refusals for the try.
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateBorrowGivingBody<Body, args_t<CtxT, T, Body>>
    void try_with(CtxT const& ctx,
                  Body&& body) & = delete("the result of a body of a lock leaves the lock, so it "
                                          "holds no reference and no address: " CRUCIBLE_RESULT_ADVICE);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateLinearBody<Body, args_t<CtxT, T, Body>>
    void try_with(CtxT const& ctx, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateStoringBody<Body, args_t<CtxT, T, Body>>
    void try_with(CtxT const& ctx, Body&& body) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateContextBody<Body, args_t<CtxT, T, Body>>
    void try_with(CtxT const& ctx, Body&& body) & = delete(CRUCIBLE_GATE_CONTEXT_BODY_REFUSAL);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateBorrowGivingBody<Body, args_t<CtxT, T const, Body>>
    void try_with(CtxT const& ctx,
                  Body&& body) const& = delete("the result of a body of a lock leaves the lock, so it holds no "
                                               "reference and no address: " CRUCIBLE_RESULT_ADVICE);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateLinearBody<Body, args_t<CtxT, T const, Body>>
    void try_with(CtxT const& ctx, Body&& body) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateStoringBody<Body, args_t<CtxT, T const, Body>>
    void try_with(CtxT const& ctx, Body&& body) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <typename CtxT, class Body>
        requires CtxMayTake<CtxT, Strategy, Level> && GateContextBody<Body, args_t<CtxT, T const, Body>>
    void try_with(CtxT const& ctx, Body&& body) const& = delete(CRUCIBLE_GATE_CONTEXT_BODY_REFUSAL);

    // The guard form is gone (design note 1).
    template <typename CtxT>
    void lock(CtxT const& ctx) const = delete("a guard of a lock leaves the outer context in scope beside it, so the "
                                              "next gate in that scope would read no level: take the lock with with "
                                              "or try_with, whose body gets the held context");

private:
    friend typename detail::start_or_end_owner<Tag>::type;

    // The door of the owner that the tag names through its mark
    // (StartOrEndOwner), at the start or the end of an owner that holds no
    // context, such as a constructor or a destructor that registers or
    // withdraws a resource.  It takes the lock with no context, so it asks no
    // Block, and a waiter sleeps.  Only a blocking lock has it, because a spin
    // waiter with no context could stand on the hot path.  It is private, and
    // only the named owner is a friend.
    //
    // The body gets the data alone, and it reaches no context that can take a
    // gate (ReachesNoGateContext), so it takes no gate through a context: the
    // gate is a leaf.  The door holds no level, so two residuals stay open.  A
    // body that calls a function with no context that runs a door with no
    // context of the same owner locks the gate a second time, and two such
    // doors of two owners that call each other deadlock, with no check.  The
    // seal of the second route is the owners row of StartOrEndOwner in
    // utils/rule-table.txt: only the named classes spell the mark, so a new
    // class with a door of its own is a line of the owners ledger, which the
    // gate refuses.  It is a line and not a compile error, so no fixture
    // carries it.  A call of this door also blocks with no Block row in the
    // type of its caller.  For the same reason, no context gives the key of
    // the futex call: the door takes it from OwnerDoorFutexKey, the one
    // source of a key with no context, and the owners row seals it as it
    // seals the door.
    template <class Body>
        requires(waits_in_kernel(Strategy)) && GateBody<Body, detail::BodyArgs<T&>>
    constexpr auto with_at_owner_start_or_end(Body&& body) & noexcept {
        auto const key = detail::OwnerDoorFutexKey::make_();
        substrate_.lock(key);
        LockHold<substrate_t> const hold{substrate_, key};
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), data_);
    }
    template <class Body>
        requires(waits_in_kernel(Strategy)) && GateBody<Body, detail::BodyArgs<T const&>>
    constexpr auto with_at_owner_start_or_end(Body&& body) const& noexcept {
        auto const key = detail::OwnerDoorFutexKey::make_();
        substrate_.lock(key);
        LockHold<substrate_t> const hold{substrate_, key};
        T const& data = data_;
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), data);
    }

    // The try of try_with: the hold of the lock with the key when the try
    // takes it, and the value of body.
    template <class Held, class Data, class Body>
    [[nodiscard]] static constexpr ::foundation::core::Option<
        gate_body_value_t<Body, detail::gate_body_args_t<Body, Held, Data>>>
    try_lend_(substrate_t& lock, typename substrate_t::key_type key, Held const& held, Data& data,
              Body&& body) noexcept {
        using Given = gate_body_result_t<Body, detail::gate_body_args_t<Body, Held, Data>>;
        using Value = ::foundation::core::body_value_t<Given>;
        if (!lock.try_lock()) {
            return ::foundation::core::Option<Value>{::foundation::core::none};
        }
        LockHold<substrate_t> const hold{lock, key};
        if constexpr (std::is_void_v<Given>) {
            detail::call_gate_body_(held, static_cast<Body&&>(body), data);
            return ::foundation::core::Option<Value>::some(::foundation::core::Unit{});
        } else {
            return ::foundation::core::Option<Value>::some(
                detail::call_gate_body_(held, static_cast<Body&&>(body), data));
        }
    }

    // Takes the bare lock for a door with a context.  A blocking lock gets the
    // tag of Alloc of the context, so a wait that sleeps posts the outbox of
    // the thread first.
    template <typename CtxT>
    constexpr void take_with_(typename substrate_t::key_type key, CtxT const& ctx) const noexcept {
        if constexpr (waits_in_kernel(Strategy)) {
            substrate_.lock(key, eff::extract_bare_from_ctx<eff::Effect::Alloc>(ctx));
        } else {
            substrate_.lock(key);
        }
    }

public:
    // The futex sleeps of the waiters of a blocking lock, for a test that
    // makes a waiter sleep past the spin of its budget.  The door takes a
    // context that owns Test.
    template <class CtxT>
        requires(waits_in_kernel(Strategy)) && eff::CtxOwnsCapability<CtxT, eff::Effect::Test>
    [[nodiscard]] std::uint32_t count_sleeps_for_test(CtxT const& /*ctx*/) const noexcept {
        return substrate_.count_sleeps_();
    }

private:
    // The lock word changes under a const Locked, so it is mutable.  The data
    // follows the lock, on the same line when it fits.
    mutable substrate_t substrate_{};
    T data_;
};

template <::foundation::linear::HoldsNoLinearValue T, typename Tag, IsGateLevel auto Level>
using SpinLocked = Locked<T, Tag, WaitStrategy::BoundedSpin, Level>;

template <::foundation::linear::HoldsNoLinearValue T, typename Tag, IsGateLevel auto Level>
using BlockingLocked = Locked<T, Tag, WaitStrategy::AcquireWait, Level>;

}  // namespace fixy::spin
