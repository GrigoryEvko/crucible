#pragma once

// The engine of a budgeted wait: a spin by the wait budget of
// foundation/os/WaitBudget.h, then a park of the caller until the predicate
// holds.
//
//   ParkOutcome                    the end of one park: woke or gave_up
//   WaitOutcome                    the end of a wait: held or gave_up
//   WaitEngine::spin_then_park(budget, predicate, park)
//                                  the wait with the counter of the core
//   WaitEngine::spin_then_park_lent(budget, lent, predicate, park)
//                                  the same wait, which lends an object of
//                                  the caller to each call of the predicate
//                                  and of the park
//   WaitEngine::spin_then_park_with_counter(counter, budget, predicate, park)
//                                  the same wait with a counter of a test:
//                                  the test door that fakes each gap
//   BackOffTurns                   the turns between two reads of a spin with
//                                  no park, from 1 up to kMostBackOffTurns
//   WaitEngine::back_off_until(site, backoff, predicate)
//                                  the spin with no park of a Div context,
//                                  which counts each sign of a lost core
//                                  for its site
//   WaitEngine::back_off_until_with_counter(counter, budget, site, backoff, predicate)
//                                  the same spin with a counter of a test
//   WaitEngine::claim_with_back_off(site, try_claim, is_free)
//                                  the claim of a lock of the form test and
//                                  test-and-set, with the back-off between
//                                  two claims in a cold function
//   SpinSite                       the kind of a site of a spin with no park
//   spin_signs_of(nondet, site)    the signs of a lost core that the spins
//                                  of a site kind counted in the process
//
// Spin
//   The spin reads the predicate after each turn of the plain arm of the
//   process (spin_turn of foundation/os/SpinHint.h), and reads the counter
//   after each round of turns (rounds).  The spin ends at the first
//   predicate that holds, when the counter shows the spin ticks of the budget
//   past its start, or when two reads of the counter lie more than the gap of
//   the budget apart: the sign that the waiter lost its core.  A budget of no
//   spin ticks reads the predicate one time and no counter, so a waiter with
//   the zero budget parks at once.
//
// Rounds
//   A round is the turns between two reads of the counter.  The first round has one
//   turn, and each round has at most two times the turns of the round before it, up
//   to check_pauses of the budget, about one microsecond.  At the pace of the round
//   before it, a round also ends with the time of the spin, and it takes at most an
//   eighth of the gap.  So the spin takes at least its time, and about one turn
//   more, also when each read of the predicate is slow.  A read of the predicate
//   that takes much longer than the reads before it makes the spin longer by that
//   time.
//
// Long part
//   The first turns of a spin are dense, as many as kDenseRounds full rounds have.
//   So a wait for an event that comes at once sees it after one pause at most.
//   Each later turn is a long turn, a pause and then plain cycles
//   (run_cycles_between_pauses of foundation/os/SpinHint.h), because a
//   hypervisor stops a core that only pauses for a long time.  A long turn takes
//   more time, so a round of them has a quarter of the turns.  An event of the
//   long part is seen some 50 ns later than an event of the dense part.
//
// Park
//   After a spin that ends with no predicate that holds, the engine calls the
//   park of the caller, and reads the predicate after each park.  A park is a
//   door of the site, such as a futex wait or the sleep of an event count.  It
//   gives woke after a wake, which can be spurious, and gave_up when a
//   deadline of the caller passed.  The wait ends with held at the first
//   predicate that holds, and with gave_up after a park that gave up and a
//   last read of the predicate that does not hold.
//
// Back-off
//   A wait of a context with no Block cannot park, so it spins until its
//   predicate holds.  The turns between two reads of the predicate double
//   after each read that finds it false, from one turn up to
//   kMostBackOffTurns.  So a waiter on a holder that lost its core, or on a
//   long queue of holders, reads the predicate at a falling rate, and its
//   spin costs few instructions and little traffic on the line of the
//   predicate.  A waiter of a short wait reads the predicate again after a
//   few turns.  The back-off is a delay after the event: a waiter at the cap
//   reads the predicate again only after kMostBackOffTurns turns.  One PAUSE
//   took about 33 ns on the development host, so a waiter can miss the event
//   for about 4 us.  The state of the back-off is a value of the caller, so
//   a caller that loses a race after a read that holds, such as the claim of
//   a lock, keeps its rate for the next spin.  The cap is a parameter of the
//   type of the state, so a site with a cap of its own, such as the fork
//   sweep of src/foundation/ThreadSlot.cpp, keeps it.
//
// Sign of a back-off
//   A spin with no park cannot end at the sign of a lost core, but the sign
//   tells that a holder or the waiter lost its core, such as on a host that
//   steals time.  So the back-off counts each sign for the kind of its site,
//   and spin_signs_of reads the count.  The back-off reads no counter before
//   the first read of the predicate that fails, so a wait that finds its
//   predicate at once reads no counter and writes no count.  After that
//   read, it reads the gap and the pauses of a check of the wait budget of
//   the process one time (foundation/os/WaitBudget.h), and it reads the
//   counter once each check_pauses turns, as the spin does.  Two reads more
//   than the gap apart are one sign.  A budget with no sign, such as the one
//   before the start-up hook, counts nothing.  The sign changes no turn of
//   the back-off.
//
// Counts of the signs
//   The process holds one count for each kind of SpinSite, in shards of one
//   cache line each, so the counts of two threads seldom share a line.  A
//   thread adds to the shard of its thread slot (foundation/ThreadSlot.h),
//   or to shard 0 before its slot claim.  A shard holds at most eight
//   counts, so SpinSite holds at most eight kinds (the check file of this
//   header).  The count changes no result, and a read of it takes the bare
//   tag of Nondet.
//
// Counter with no tag
//   Each other read of the counter of the base takes the bare tag of Nondet
//   (fixy/os/SpinBudget.h), because its value can reach a result.  The read
//   of the engine takes no tag, so that a wait of a context with no Nondet
//   reads the sign too.  It is sound, because the read is private to the
//   engine (EngineCounter), it gives no tick value to any caller, and
//   the engine uses it only to choose between its own arms: one more turn,
//   or the end of the spin.  The back-off uses it only for the count of a
//   sign, which a reader reads with the tag.  The result of a wait is the
//   outcome of its predicate and of the park of the caller, so no value of
//   the counter reaches a computed result, which is the purpose of the rule
//   of Nondet (neg_os_wait_engine_counter_read_outside_the_engine).
//   A park that writes a flag of its own learns that a spin ended.  No park of
//   a wait of the base writes one.
//
// Bodies
//   The predicate and the park are objects that the caller names: the doors
//   take them by a reference that is not const, so no temporary binds, and
//   the rule must-consume reads each such object in its caller.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  Its door
// file src/foundation/os/WaitEngine.cpp holds the counts of the signs.

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/Backoff.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Convert.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/SpinHint.h>
#include <foundation/os/WaitBudget.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::os {

// The end of one park of a wait (park).
enum class ParkOutcome : std::uint8_t {
    // A wake ended the park, or the park did not sleep.  The wake can be
    // spurious.
    woke,
    // A deadline of the caller passed.
    gave_up,
};

// The end of a wait of the engine (park).
enum class WaitOutcome : std::uint8_t {
    // The predicate holds.
    held,
    // A park gave up, and the predicate did not hold after it.
    gave_up,
};

class WaitEngine;

namespace detail {
class UnaskedWait;
}  // namespace detail

// The read of the counter of the core with no tag of Nondet (counter with
// no tag).  Its read is private, and its two readers are the engine and the wait of
// the engine that asks nothing (UnaskedWait).
class EngineCounter final : ::foundation::NoObject<EngineCounter> {
    friend class ::foundation::os::WaitEngine;
    friend class ::foundation::os::detail::UnaskedWait;

    [[nodiscard]] static std::uint64_t read_() noexcept { return read_spin_counter(); }
};

// A counter of a test for the test door of the engine: a call that gives a
// value of a counter that only rises.
template <class Counter>
concept SpinCounterSource = requires(Counter& counter) {
    { counter.read() } noexcept -> std::same_as<std::uint64_t>;
};

// A predicate of a wait: a call with no argument that gives a bool.  The wait
// calls it many times with no consume, so it holds no linear value by value
// (LentCall of foundation/Linear.h).  No capture of the predicate can keep a borrow
// of a local of it past the wait (StoresNoBorrowOutside of
// foundation/core/CaptureStore.h).  The caller names the predicate, so the check
// reads it as an object that the caller can read after the wait.  The park and the
// forms with a lent object hold the same two rules.
template <class Predicate>
concept WaitPredicate =
    ::foundation::core::StoresNoBorrowOutside<Predicate&> && ::foundation::linear::LentNothrowCallTo<bool, Predicate&>;

// A park of a wait: a call with no argument that gives a ParkOutcome.
template <class Park>
concept WaitPark =
    ::foundation::core::StoresNoBorrowOutside<Park&> && ::foundation::linear::LentNothrowCallTo<ParkOutcome, Park&>;

// A predicate and a park of a wait that borrow one object of the caller: a
// call with a reference to the LENT object (lent).  The object can keep no borrow
// of a local of the predicate or of the park (LentArgument of
// foundation/core/CaptureStore.h).
template <class Predicate, class Lent>
concept LentWaitPredicate =
    ::foundation::core::StoresNoBorrowOutside<Predicate&> && ::foundation::core::LentArgument<Lent&>
    && ::foundation::linear::LentNothrowCallTo<bool, Predicate&, Lent&>;
template <class Park, class Lent>
concept LentWaitPark = ::foundation::core::StoresNoBorrowOutside<Park&> && ::foundation::core::LentArgument<Lent&>
                    && ::foundation::linear::LentNothrowCallTo<ParkOutcome, Park&, Lent&>;

// Two bodies of a wait, of which one stores a borrow outside its call.  The refused
// overload of each door of the engine states it.
template <class First, class Second>
concept StoringWaitBodies =
    !::foundation::core::StoresNoBorrowOutside<First&> || !::foundation::core::StoresNoBorrowOutside<Second&>;

// The full rounds whose turns the dense part of a spin has, about 10 microseconds,
// and the share of the turns of a full round that a round of long turns has (long
// part).
inline constexpr std::uint32_t kDenseRounds = 10;
inline constexpr std::uint32_t kLongRoundShare = 4;

// The share of the gap of a lost core that one round takes at most (rounds).
inline constexpr std::uint64_t kRoundShareOfTheGap = 8;

// The facts of a round of a spin that ended, from which the next one comes: its
// turns, the most turns of the next one, its time, the time that is left of the
// spin, and the gap of a lost core or zero.  The times are ticks of the counter.
struct SpinRound final {
    std::uint32_t turns = 1;
    std::uint32_t most = 1;
    std::uint64_t elapsed = 0;
    std::uint64_t left = 0;
    std::uint64_t gap = 0;
};

// The turns of the next round (rounds): two times the turns of the last one, up to
// the most, and no more than fit in the time that is left and in an eighth of the
// gap at the pace of the last round.  It is at least one turn.  The products fit in
// 64 bits for a time of less than 2^55 ticks, because a round has at most 512 turns.
// For a longer time, the count still lies between one and two times the last one.
[[nodiscard]] constexpr std::uint32_t next_round_turns(SpinRound const& round) noexcept {
    std::uint32_t const grown = round.turns <= round.most / 2 ? 2 * round.turns : round.most;
    std::uint64_t const share = round.gap / kRoundShareOfTheGap;
    std::uint64_t const longest = share == 0 || round.left < share ? round.left : share;
    if (round.elapsed * grown <= longest * round.turns) [[likely]]
        return grown;
    std::uint64_t const fitting = longest * round.turns / round.elapsed;
    if (fitting >= grown) return grown;
    return fitting == 0 ? 1 : ::foundation::core::saturating_narrow<std::uint32_t>(fitting);
}

// The most turns between two reads of a spin with no park (back-off).
inline constexpr std::int64_t kMostBackOffTurns = 128;

// The domain of a count of the turns of a back-off.
struct BackOffTurnDomain final {};

// The turns between two reads of a spin with no park: one at the first read,
// and twice as many after each read that finds the predicate false, up to
// kMostBackOffTurns (back-off).
using BackOffTurns =
    ::foundation::core::Backoff<::foundation::core::unit::Count<BackOffTurnDomain>, 1, kMostBackOffTurns>;

// The kind of a site of a spin with no park, whose signs of a lost core the
// process counts (counts of the signs).  The shard of the counts holds one
// cache line of eight counts, so the enum holds at most eight kinds.
enum class SpinSite : std::uint8_t {
    // The claim with no bound of Locked (foundation/Locked.h).
    locked_claim = 0,
    // The lock of the strategy BoundedSpin (fixy/os/SpinLock.h).
    spin_gate = 1,
    // The lock of WideAtomicByLock (foundation/os/WideAtomic.h).
    wide_atomic_lock = 2,
    // The wait of a read for an even sequence of AtomicSnapshot
    // (fixy/concurrent/AtomicSnapshot.h).
    snapshot_read = 3,
    // The wait of a call of Once for the end of its run (fixy/handle/Once.h).
    once_wait = 4,
    // The wait for the registration of the fork sweep of the thread slots
    // (src/foundation/ThreadSlot.cpp).
    fork_sweep = 5,
    // The wait for the start of the allocation root
    // (src/foundation/alloc/Root.cpp).
    root_start = 6,
    // The wait for the repair of the allocation root after a fork
    // (src/foundation/alloc/Root.cpp).
    root_repair = 7,
};

// The count of the kinds of SpinSite, and the cells of one shard of the
// counts (counts of the signs).
inline constexpr std::size_t kSpinSiteCount = 8;

// The domain of a count of the signs of a lost core.
struct SpinSignDomain final {};

// A count of the signs of a lost core of the spins of one site kind.
using SpinSigns = ::foundation::core::CountOf<SpinSignDomain, std::uint64_t>;

// The signs that the spins of site counted in the process, in each thread
// (counts of the signs).  The count changes from run to run, so the read
// takes the bare tag of Nondet.  Complexity: one read of each shard.
[[nodiscard]] SpinSigns spin_signs_of(::foundation::core::Nondet nondet, SpinSite site) noexcept;

// The engine of a budgeted wait (spin, park).
class WaitEngine final : ::foundation::NoObject<WaitEngine> {
public:
    // The wait with the counter of the core.  Complexity: a spin of at most
    // the spin ticks of the budget and one more round of check_pauses turns,
    // then one read of the predicate after each park.
    template <class Predicate, class Park>
        requires WaitPredicate<Predicate> && WaitPark<Park>
    [[nodiscard]] static WaitOutcome spin_then_park(WaitBudget const& budget, Predicate& predicate,
                                                    Park& park) noexcept {
        auto read = []() noexcept { return EngineCounter::read_(); };
        if (spin_(read, budget, predicate)) return WaitOutcome::held;
        return park_(predicate, park);
    }

    // A body that stores a borrow outside its call binds to the refused overload of
    // its door, here and below, so the refusal gives its reason.
    template <class Predicate, class Park>
        requires StoringWaitBodies<Predicate, Park>
    static void spin_then_park(WaitBudget const&, Predicate&, Park&) = delete(CRUCIBLE_WAIT_BODY_REFUSAL);

    // The wait with the counter of the core and an object that the caller
    // lends to each call of the predicate and of the park (lent).  A
    // predicate that reads a linear object of its caller, such as the handle
    // of a channel, takes the object as a parameter, so no closure holds a
    // reference to it.  Complexity: the complexity of spin_then_park.
    template <class Lent, class Predicate, class Park>
        requires LentWaitPredicate<Predicate, Lent> && LentWaitPark<Park, Lent>
    [[nodiscard]] static WaitOutcome spin_then_park_lent(WaitBudget const& budget, Lent& lent, Predicate& predicate,
                                                         Park& park) noexcept {
        auto read = []() noexcept { return EngineCounter::read_(); };
        if (spin_(read, budget, predicate, lent)) return WaitOutcome::held;
        return park_(predicate, park, lent);
    }
    template <class Lent, class Predicate, class Park>
        requires StoringWaitBodies<Predicate, Park>
    static void spin_then_park_lent(WaitBudget const&, Lent&, Predicate&, Park&) = delete(CRUCIBLE_WAIT_BODY_REFUSAL);

    // The wait with a counter of a test, which fakes the time between two
    // reads: the test door of the sign and of the budget.
    template <class Counter, class Predicate, class Park>
        requires SpinCounterSource<Counter> && WaitPredicate<Predicate> && WaitPark<Park>
    [[nodiscard]] static WaitOutcome spin_then_park_with_counter(Counter& counter, WaitBudget const& budget,
                                                                 Predicate& predicate, Park& park) noexcept {
        auto read = [&counter]() noexcept { return counter.read(); };
        if (spin_(read, budget, predicate)) return WaitOutcome::held;
        return park_(predicate, park);
    }

    // Spins with the plain arm of the process until predicate holds, with
    // the turns of backoff between two reads, and doubles backoff after each
    // read that finds the predicate false, up to the cap of its type
    // (back-off).  Each sign of a lost core counts for site (sign of a
    // back-off).  A predicate that holds at the first read reads no counter
    // and no budget.  The rest of the wait runs in a cold function that takes
    // a copy of the predicate, which holds the same references, so the
    // predicate copies with no exception.  The copy of a const predicate is
    // const, so each turn runs the call that the gate judged.  Complexity: one
    // read of the predicate for each cap of turns at the cap, and one read of
    // the counter for each check_pauses turns of the budget of the process.
    template <class Domain, std::int64_t Most, class Predicate>
        requires WaitPredicate<Predicate> && std::is_nothrow_copy_constructible_v<Predicate>
    static void back_off_until(SpinSite site,
                               ::foundation::core::Backoff<::foundation::core::unit::Count<Domain>, 1, Most>& backoff,
                               Predicate& predicate) noexcept {
        if (::foundation::linear::call_lent(predicate)) [[likely]]
            return;
        using Turns = ::foundation::core::Backoff<::foundation::core::unit::Count<Domain>, 1, Most>;
        backoff = back_off_with_the_core_counter_<Turns, Predicate>(site, backoff, predicate);
    }
    template <class Domain, std::int64_t Most, class Predicate>
        requires(!::foundation::core::StoresNoBorrowOutside<Predicate&>)
    static void back_off_until(SpinSite, ::foundation::core::Backoff<::foundation::core::unit::Count<Domain>, 1, Most>&,
                               Predicate&) = delete(CRUCIBLE_WAIT_BODY_REFUSAL);

    // The back-off with a counter of a test and the budget of the test, which
    // fake the time between two reads: the test door of the sign of a
    // back-off.
    template <class Counter, class Domain, std::int64_t Most, class Predicate>
        requires SpinCounterSource<Counter> && WaitPredicate<Predicate>
    static void
    back_off_until_with_counter(Counter& counter, WaitBudget const& budget, SpinSite site,
                                ::foundation::core::Backoff<::foundation::core::unit::Count<Domain>, 1, Most>& backoff,
                                Predicate& predicate) noexcept {
        if (::foundation::linear::call_lent(predicate)) return;
        auto read = [&counter]() noexcept { return counter.read(); };
        back_off_(read, budget, site, backoff, predicate);
    }

    // Claims a lock of the form test and test-and-set (claim with a
    // back-off): try_claim takes the lock and gives true, or gives false,
    // and is_free reads that the lock is free with no write.  A first claim
    // that takes the lock reads no counter and keeps the frame of a test and
    // a return.  Else the claim backs off on is_free between two claims in
    // a cold function, which counts each sign for site.  Complexity: one
    // claim, and after a failed claim the back-off for each later holder.
    template <class TryClaim, class IsFree>
        requires WaitPredicate<TryClaim> && WaitPredicate<IsFree> && std::is_nothrow_copy_constructible_v<TryClaim>
              && std::is_nothrow_copy_constructible_v<IsFree>
    static void claim_with_back_off(SpinSite site, TryClaim& try_claim, IsFree& is_free) noexcept {
        if (::foundation::linear::call_lent(try_claim)) [[likely]]
            return;
        claim_after_a_back_off_<TryClaim, IsFree>(site, try_claim, is_free);
    }
    template <class TryClaim, class IsFree>
        requires StoringWaitBodies<TryClaim, IsFree>
    static void claim_with_back_off(SpinSite, TryClaim&, IsFree&) = delete(CRUCIBLE_WAIT_BODY_REFUSAL);

private:
    friend class detail::UnaskedWait;

    // The claims after a first claim that failed (claim with a back-off).
    // It takes copies of the two calls, which hold the same references, so
    // the path of a first claim that takes the lock stores neither of them.
    // Each call runs through call_lent (foundation/Linear.h).  The caller names
    // the two types, because a deduced type loses the const of the object.  A
    // copy that is not const runs a different call of a class with two calls,
    // and no gate judged that call.  The back-off is the one of back_off_until
    // with no question about the captures, which claim_with_back_off asked.
    template <class TryClaim, class IsFree>
    CRUCIBLE_COLD static void claim_after_a_back_off_(SpinSite site, TryClaim try_claim, IsFree is_free) noexcept {
        BackOffTurns backoff = BackOffTurns::first();
        do {
            if (!::foundation::linear::call_lent(is_free)) {
                backoff = back_off_with_the_core_counter_<BackOffTurns, IsFree>(site, backoff, is_free);
            }
        } while (!::foundation::linear::call_lent(try_claim));
    }

    // The back-off with the counter of the core and the budget of the
    // process, after a first read that failed.  It gives the state of the
    // back-off after the wait.  It is cold and out of line, and it takes the
    // state and the predicate by value, so the path of a wait whose first
    // read holds stores neither of them and keeps the frame of a test and a
    // return.  back_off_ calls the copy of the predicate through call_lent
    // (foundation/Linear.h).  The caller names Predicate, so the copy of a
    // const predicate stays const (claim_after_a_back_off_).
    template <class Turns, class Predicate>
    [[nodiscard]] CRUCIBLE_COLD static Turns back_off_with_the_core_counter_(SpinSite site, Turns backoff,
                                                                             Predicate predicate) noexcept {
        auto read = []() noexcept { return EngineCounter::read_(); };
        // The back-off reads only the check and the gap of the budget, so it states no spin.
        back_off_(read, detail::process_wait_facts.read_stated_budget(SpinTime{}), site, backoff, predicate);
        return backoff;
    }

    // The back-off after a first read that failed (back-off, sign of a
    // back-off).  The counter is read once each check_pauses turns of the
    // budget, over the rounds, and only when the budget reads the sign.
    template <class Read, class Turns, class Predicate>
    static void back_off_(Read& read, WaitBudget const& budget, SpinSite site, Turns& backoff,
                          Predicate& predicate) noexcept {
        SpinArm const arm = spin_choice_of_process().plain;
        std::uint64_t const gap = budget.gap_ticks().raw();
        std::uint32_t const check = budget.check_pauses().raw();
        bool const has_sign = budget.has_sign();
        std::uint64_t last = has_sign ? read() : 0;
        std::uint32_t since_read = 0;
        do {
            for (std::int64_t turn = 0; turn < backoff.count().raw(); ++turn) {
                spin_turn(arm);
                if (has_sign && ++since_read == check) {
                    since_read = 0;
                    std::uint64_t const now = read();
                    if (now - last > gap) [[unlikely]] {
                        count_sign_(site);
                    }
                    last = now;
                }
            }
            backoff = backoff.doubled();
        } while (!::foundation::linear::call_lent(predicate));
    }

    // Adds one sign to the count of site in the shard of the calling thread
    // (counts of the signs, src/foundation/os/WaitEngine.cpp).
    [[gnu::cold]] static void count_sign_(SpinSite site) noexcept;

    // True when the predicate held before the spin ended (spin).  Each call
    // of the predicate gets the lent objects, none or one (lent).
    template <class Read, class Predicate, class... Lent>
    [[nodiscard]] static bool spin_(Read& read, WaitBudget const& budget, Predicate& predicate,
                                    Lent&... lent) noexcept {
        if (predicate(lent...)) return true;
        std::uint64_t const spin = budget.spin_ticks().raw();
        if (spin == 0) return false;
        std::uint64_t const gap = budget.gap_ticks().raw();
        std::uint32_t const check = budget.check_pauses().raw();
        SpinArm const arm = spin_choice_of_process().plain;
        std::uint64_t const start = read();
        std::uint64_t last = start;
        // The turns that are left of the dense part, and the turns of the next round.
        std::uint32_t dense = kDenseRounds * check;
        std::uint32_t turns = 1;
        for (;;) {
            for (std::uint32_t turn = 0; turn < turns; ++turn) {
                spin_turn(arm);
                if (dense == 0) [[unlikely]]
                    run_cycles_between_pauses();
                if (predicate(lent...)) return true;
            }
            dense -= turns < dense ? turns : dense;
            std::uint64_t const now = read();
            if (gap != 0 && now - last > gap) [[unlikely]] {
                return false;
            }
            std::uint64_t const spun = now - start;
            if (spun >= spin) return false;
            turns = next_round_turns(SpinRound{.turns = turns,
                                               .most = dense == 0 ? check / kLongRoundShare : check,
                                               .elapsed = now - last,
                                               .left = spin - spun,
                                               .gap = gap});
            last = now;
        }
    }

    // The parks after a spin that ended with no predicate that holds (park).
    // Each call of the predicate and of the park gets the lent objects.
    template <class Predicate, class Park, class... Lent>
    [[nodiscard]] static WaitOutcome park_(Predicate& predicate, Park& park, Lent&... lent) noexcept {
        for (;;) {
            if (park(lent...) == ParkOutcome::gave_up) {
                return predicate(lent...) ? WaitOutcome::held : WaitOutcome::gave_up;
            }
            if (predicate(lent...)) return WaitOutcome::held;
        }
    }
};

namespace detail {

// The wait of the engine with no question about the captures of its two bodies, for a
// wait of the base that calls a body of its caller from a closure of its own.  That
// closure holds the body by reference, so the store check reads each value in the body
// as an object of the caller, and it would refuse a body that holds a View by value.
// Such a wait asks the body itself, in the form that its caller gave.  The plugin rule
// owners refuses this name outside the base.
//
// The function repeats the body of the public doors.  One common function would add a
// layer to inline, and the compiler then picks other registers in the loop of a pool.  A
// mark as an empty parameter costs no instruction, but it moves an inlining decision too.
// So the mark of a search is a template argument (UnaskedSearch of
// fixy/concurrent/SleepRoster.h).
class UnaskedWait final : ::foundation::NoObject<UnaskedWait> {
public:
    template <class Predicate, class Park, class... Lent>
        requires(::foundation::core::LentArgument<Lent&> && ...)
             && ::foundation::linear::LentNothrowCallTo<bool, Predicate&, Lent&...>
             && ::foundation::linear::LentNothrowCallTo<ParkOutcome, Park&, Lent&...>
    [[nodiscard]] static WaitOutcome spin_then_park(WaitBudget const& budget, Predicate& predicate, Park& park,
                                                    Lent&... lent) noexcept {
        auto read = []() noexcept { return EngineCounter::read_(); };
        if (WaitEngine::spin_(read, budget, predicate, lent...)) return WaitOutcome::held;
        return WaitEngine::park_(predicate, park, lent...);
    }
};

}  // namespace detail

}  // namespace foundation::os
