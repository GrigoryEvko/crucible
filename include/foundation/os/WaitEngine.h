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
//   Doze                           the state of a wait whose partner wakes
//                                  nobody: step(before_sleep) pauses, and later
//                                  sleeps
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
//   A wait of a context with no Block cannot park, so it spins, and a long wait of some
//   sites then sleeps (long back-off).  The turns between two reads of the predicate double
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
// Long back-off
//   A holder of a lock holds it for some 100 ns.  A wait that lasts longer than the
//   default spin of the process (foundation/os/WaitBudget.h) has a holder that lost its
//   core, or many threads that take the lock in turns.  In the first case the waiter holds a
//   core that the holder could take, so it must sleep.  In the second case a sleep only
//   makes the wait longer.  The progress tells the two cases apart: a value that a site
//   reads beside its predicate, such as the holder of a lock or the sequence of a snapshot.
//   After the default spin, the back-off takes a last look of kLastLookTurns turns, and it
//   reads the progress after each turn.  A progress that stands still in the look makes the
//   back-off sleep, and it spins again after the sleep.  A progress that changes starts the
//   time of the spin again.  The look reads often, because one thread can take a lock again
//   and again, and it can then be the holder at each read of a back-off at its cap.
//
//   The sleeps of one wait take the times of a doze, up to kLongestBackOffSleep.  The new
//   spin starts with one turn, because a lock that many threads take is free only for
//   moments, and a waiter that reads it once after each sleep would miss most of them.  A
//   spin reaches its cap of turns before a sleep, also with a default spin of zero.
//
//   Only Div admits such a sleep (doze), so a door names a progress only when it asks the
//   context of its caller for Div.  Beside the progress it names the body that answers for
//   the outbox before each sleep (foundation/os/OutboxAnswer.h).
//
//   A back-off with no progress never sleeps.  Such is the
//   one of a spin gate, whose strategy claims that its wait stays out of the kernel
//   (foundation/algebra/lattices/WaitLattice.h), and the one of each site with no context.
//   The holder wakes nobody, so it pays nothing for a waiter, and the waiter sees the
//   release at the end of its sleep.
//
// Sign of a back-off
//   The sign of a lost core tells that a holder or the waiter lost its core, such as on
//   a host that steals time.  So the back-off counts each sign for the kind of its site,
//   and spin_signs_of reads the count.  The back-off reads no counter before
//   the first read of the predicate that fails, so a wait that finds its
//   predicate at once reads no counter and writes no count.  After that
//   read, it reads the wait budget of
//   the process one time (foundation/os/WaitBudget.h), and it reads the
//   counter once each check_pauses turns, as the spin does.  Two reads more
//   than the gap apart are one sign.  A budget with no sign, such as the one
//   before the start-up hook, counts nothing.  The sign ends the spin of a back-off whose
//   progress stands still, as it ends the spin of the engine.  In a back-off with no
//   progress it changes no turn.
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
// Doze
//   A waiter whose partner cannot wake it, such as the reader of a word that a
//   hot thread writes, cannot park: nobody would end the park.  It dozes.  It
//   makes one step after each read that found nothing.  A step is one turn
//   while the spin lasts.  The spin takes kDozeSpin, or the default spin that the
//   program set (foundation/os/WaitBudget.h), over the rounds of the engine, and the
//   sign of a lost core ends it.  Each later step is a sleep that ends by itself: 50
//   microseconds first, and twice the time after each one, up to one millisecond
//   (kLongestDoze).
//
//   So a long wait costs one or two calls of the kernel in each millisecond in
//   place of a whole core.  The partner can end the wait during a sleep, and
//   then the waiter reads it at the end of that sleep.  This delay is the sleep,
//   the timer slack of the kernel, and the time until the kernel runs the
//   thread, which can be some milliseconds on a loaded host.  So a doze stands
//   only where no partner can wake the waiter.
//
//   step_on(word, before_sleep) is the step of a waiter whose partner wakes a word
//   (NapWord of foundation/os/WakeWord.h).  After the spin, the waiter marks the
//   word, makes check_pauses more pauses, which are about one microsecond on each
//   host (foundation/os/WaitBudget.h), and then naps on the word: one millisecond
//   first, and twice the time up to Nap::longest().  The partner ends such a nap at
//   once.  The time covers a wake that it missed, and a cause that wakes no word,
//   such as a stop test.
//
//   A doze on a word spins only when the guess of the word says so (guess of a napper
//   of foundation/os/WakeWord.h).  end_on(word) ends the wait.  It takes the mark back,
//   and it notes whether the cause came inside of the spin.  A wait that napped at once
//   made no spin, so its time decides, less about the cost of its wake.  About eleven
//   late causes in a row end the spins, and three early ones start them again.  So a
//   side whose answers take a millisecond burns no core before its nap, and a side
//   whose answers take 20 microseconds is awake for each of them.  A wrong guess costs
//   one wake.  A default spin that the program set turns the guess off, and each wait
//   then spins for that time.
//
//   The first nap of a wait with no spin takes the time of a spin (kNapForSpin), and the
//   longer naps follow.  So the last sleep of the wait is as short as after a spin, and
//   its wake is as fast.  A process with a CPU limit has no such nap (has_nap_for_spin).
//
//   The guess is not the best rule in one place: more busy threads than cores, with no
//   CPU limit.  There a spin takes the core that the partner needs.  Two busy threads
//   for each core and answers of 50 to 300 us went 1.2 to 1.6 times as fast with no spin.
//   No fact of the process shows this place, and the spin sees no sign, because it keeps
//   its core.  Such a program sets a default spin of zero (fix_default_spin of
//   fixy/concurrent/EventCount.h).
//
//   A sleep ends with no help of another thread, so a doze adds no way to stop
//   for ever that a spin does not have.  So Div admits it, and Block is not
//   necessary (foundation/effects/Effect.h).  The steps take no context, because this
//   layer names none.  Each door that steps a doze for a caller asks the context of
//   the caller for the right to doze (foundation/effects/DozeRight.h), as wait_scope of
//   fixy/session/Watch.h does.
//
//   A step calls before_sleep() right before each sleep, and the body answers for the
//   outbox of the thread (foundation/os/OutboxAnswer.h).  So no block of another heap
//   waits in the outbox of a thread that dozes.  A turn of the spin calls no body.
//
//   A sleep whose time passed tells the pauses that it stands for, one for each
//   kDozePauseNanos.  A turn of the spin tells none, because the counter decides how
//   many turns a spin has.  A sleep that a wake or a signal ended early tells none
//   too, because nobody knows how long it was.  So the count of a waiter, such as the
//   watch of fixy/session/Watch.h, never runs ahead of the time.
//
//   After a sleep that ended early, the next one takes half of the time.  So a
//   thread that gets a signal in each millisecond, as from a profiler, still has
//   sleeps whose time passes, and its count goes on.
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
#include <foundation/Platform.h>
#include <foundation/core/Backoff.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Convert.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/OutboxAnswer.h>
#include <foundation/os/SpinHint.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WakeWord.h>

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
class Doze;

namespace detail {
class UnaskedWait;
}  // namespace detail

// The read of the counter of the core with no tag of Nondet (counter with
// no tag).  Its read is private, and its three readers are the engine, the wait of
// the engine that asks nothing (UnaskedWait) and a doze.
class EngineCounter final : ::foundation::NoObject<EngineCounter> {
    friend class ::foundation::os::WaitEngine;
    friend class ::foundation::os::Doze;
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

// The progress of a back-off that can sleep (long back-off): a call with no argument that
// gives a value.  A value that stands still for some microseconds says that the thread that
// the wait waits for does not go on.
template <class Progress>
concept WaitProgress = ::foundation::core::StoresNoBorrowOutside<Progress&>
                    && ::foundation::linear::LentNothrowCallTo<std::uint64_t, Progress&>;

// The bodies of the long part of a back-off as a pack: none for a wait that never sleeps,
// or its progress and then its answer for the outbox (foundation/os/OutboxAnswer.h).
template <class... LongWait>
concept NoneOrALongWait =
    sizeof...(LongWait) == 0
    || (sizeof...(LongWait) == 2 && WaitProgress<LongWait...[0]> && AnswersForTheOutbox<LongWait...[1]>
        && ::foundation::core::StoresNoBorrowOutside<LongWait...[1]&>
        && (std::is_nothrow_copy_constructible_v<LongWait> && ...));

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

// The bodies of a wait, of which one stores a borrow outside its call.  The refused
// overload of each door of the engine states it.
template <class... Bodies>
concept StoringWaitBodies = (!::foundation::core::StoresNoBorrowOutside<Bodies&> || ...);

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

// The course of one spin over its rounds (rounds, long part): the start, the last read
// of the counter, the turns that are left of the dense part, and the turns of the round.
// The spin of the engine and the spin of a doze follow it, so both end at the same time.
class SpinCourse final {
public:
    // No spin.
    constexpr SpinCourse() noexcept = default;

    // The course of a spin by the budget that starts at this value of the counter.
    constexpr SpinCourse(WaitBudget const& budget, std::uint64_t start) noexcept
        : start_{start}, last_{start}, dense_left_{kDenseRounds * budget.check_pauses().raw()} {}

    // The value of the counter at the start.
    [[nodiscard]] constexpr std::uint64_t start() const noexcept { return start_; }

    // The turns of the round, and whether each of them is a long turn.
    [[nodiscard]] constexpr std::uint32_t turns() const noexcept { return turns_; }
    [[nodiscard]] constexpr bool is_long() const noexcept { return dense_left_ == 0; }

    // Ends the round at this value of the counter.  True when the spin has a next
    // round, and false when its time passed or when the waiter lost its core.
    [[nodiscard]] CRUCIBLE_INLINE constexpr bool goes_on(WaitBudget const& budget, std::uint64_t now) noexcept {
        dense_left_ -= turns_ < dense_left_ ? turns_ : dense_left_;
        std::uint64_t const gap = budget.gap_ticks().raw();
        if (gap != 0 && now - last_ > gap) [[unlikely]]
            return false;
        std::uint64_t const spin = budget.spin_ticks().raw();
        std::uint64_t const spun = now - start_;
        if (spun >= spin) return false;
        std::uint32_t const check = budget.check_pauses().raw();
        turns_ = next_round_turns(SpinRound{.turns = turns_,
                                            .most = is_long() ? check / kLongRoundShare : check,
                                            .elapsed = now - last_,
                                            .left = spin - spun,
                                            .gap = gap});
        last_ = now;
        return true;
    }

private:
    std::uint64_t start_ = 0;
    std::uint64_t last_ = 0;
    std::uint32_t dense_left_ = 0;
    std::uint32_t turns_ = 1;
};

// The most turns between two reads of a spin with no park (back-off).
inline constexpr std::int64_t kMostBackOffTurns = 128;

// The domain of a count of the turns of a back-off.
struct BackOffTurnDomain final {};

// The turns between two reads of a spin with no park: one at the first read,
// and twice as many after each read that finds the predicate false, up to
// kMostBackOffTurns (back-off).
using BackOffTurns =
    ::foundation::core::Backoff<::foundation::core::unit::Count<BackOffTurnDomain>, 1, kMostBackOffTurns>;

// The time that one pause of a sleep of a doze stands for (doze).
inline constexpr std::uint32_t kDozePauseNanos = 32;

// The longest sleep of a doze with no word, which is also its first nap on a word.
inline constexpr Nap kLongestDoze = Nap::of_microseconds(1000);

// The nap that a wait on a word takes in place of its spin (doze).  It uses one fact of a
// virtual machine: the hypervisor polls for the wake of a CPU that sleeps for a short time,
// about 200 microseconds with KVM, and each longer sleep makes the wake about 10
// microseconds longer.  With this nap, the last sleep of a wait is as short as after a spin.
// So causes that come after 200 to 250 microseconds keep the fast wake.  The nap costs one
// more wake for each late cause, which takes about 10 microseconds of CPU time in a virtual
// machine.  A host with no such poll pays this wake and gets nothing for it.
inline constexpr Nap kNapForSpin = Nap::of_microseconds(kDozeSpin.nanoseconds / 1000);

// True when a wait with no spin takes kNapForSpin first.  In a process with a CPU limit, the
// spin takes 10 microseconds, so the nap would help only the causes that come after 200 to
// 210 microseconds.  Its wake uses the quota of each other wait, so such a wait takes its
// long nap at once.
[[nodiscard]] constexpr bool has_nap_for_spin(CpuAllowance allowance) noexcept {
    return allowance != CpuAllowance::limited;
}

// The longest sleep of a long back-off.  A release wakes no waiter, so a longer sleep adds
// to the longest wait.  Eight threads on four cores took one lock for 1 us, and then worked
// for 10 us.  The p99.9 of a take was 85 us with it, and 4.4 ms with no sleep.
inline constexpr Nap kLongestBackOffSleep = Nap::of_microseconds(200);

// The turns of the last look of a back-off before its sleep, with a read after each one:
// about 2 microseconds.  Threads that take one lock in turns change it in that time.
inline constexpr std::uint32_t kLastLookTurns = 64;

// The state of one wait that dozes (doze).  The waiter reads its condition, and
// makes one step after each read that finds it false.  A new wait takes a new
// state, so its first steps are pauses.
class Doze final {
public:
    constexpr Doze() noexcept = default;

    // One turn while the spin lasts, and then one sleep after before_sleep().  Gives the
    // pauses that a sleep stands for, and none for a turn or for a sleep that ended early.
    // Complexity: one turn, or the cost of before_sleep and one futex call.
    template <AnswersForTheOutbox BeforeSleep>
    CRUCIBLE_INLINE SpinPauses step(BeforeSleep const& before_sleep) noexcept {
        if (turns_left_ == 0 && !begins_a_round_()) [[unlikely]]
            return sleep<BeforeSleep>(kLongestDoze, before_sleep);
        return take_a_turn_();
    }

    // The step of a waiter whose partner notifies the word.  The waiter calls end_on
    // when its wait ends.  Complexity: one turn, or one mark and one turn, or the cost of
    // before_sleep and one futex call.
    template <AnswersForTheOutbox BeforeSleep>
    CRUCIBLE_INLINE SpinPauses step_on(NapWord const& word, BeforeSleep const& before_sleep) noexcept {
        if (turns_left_ == 0 && !begins_a_round_on_(word) && !marks_first_(word)) [[unlikely]]
            return nap_after_<BeforeSleep>(word, before_sleep);
        return take_a_turn_();
    }

    // The end of a wait whose steps were on the word: takes its mark back, and notes in
    // its guess when the cause came.  A cause inside of the spin leaves a guess that knows no
    // late cause as it is, so the end of a short wait is two loads.  Complexity: two loads,
    // or two stores more and one read of the counter.
    CRUCIBLE_INLINE void end_on(NapWord const& word) noexcept {
        word.unmark();
        if (stage_ == Stage::fresh || (stage_ == Stage::spinning && word.guess() == WaitGuess{})) [[likely]]
            return;
        note_cause_(word);
    }

    // The next sleep after before_sleep(), with no spin before it, and with a time of at
    // most longest.  The back-off of the engine calls it after a spin of its own (long
    // back-off).  It is cold and takes a copy of the body, which holds the same references.
    // So the flush of the body writes nothing into the frame of the waiter, and the waiter
    // keeps the frame of a wait that never sleeps.  Complexity: the cost of before_sleep and
    // one futex call.
    template <AnswersForTheOutbox BeforeSleep>
    CRUCIBLE_COLD SpinPauses sleep(Nap longest, BeforeSleep before_sleep) noexcept {
        static_cast<void>(::foundation::linear::call_lent(before_sleep));
        return sleep_at_most_(longest);
    }

    // The sleeps of the wait whose whole time passed, at most kMostSleeps, for a test.
    [[nodiscard]] constexpr std::uint32_t count_sleeps() const noexcept { return sleeps_; }

private:
    static constexpr std::uint8_t kMostSleeps = 0xFF;

    enum class Stage : std::uint8_t {
        fresh,  // before the first read of the counter
        spinning,  // in the spin
        resting,  // in the nap that stands for the spin
        sleeping,  // after the spin, or after the nap that stands for it
    };

    // One turn of the round.  The pause stands in the loop of the waiter, and not
    // behind a call.
    CRUCIBLE_INLINE SpinPauses take_a_turn_() noexcept {
        --turns_left_;
        CRUCIBLE_SPIN_PAUSE;
        if (is_long_) [[unlikely]]
            run_cycles_between_pauses();
        return SpinPauses{std::uint32_t{0}};
    }

    // True when the spin has a next round, whose turns are then in turns_left_
    // (src/foundation/os/WaitEngine.cpp).
    [[nodiscard]] CRUCIBLE_COLD bool begins_a_round_() noexcept;
    // The same for a wait on the word, which has no spin when the guess of the word says
    // that its cause comes late.
    [[nodiscard]] CRUCIBLE_COLD bool begins_a_round_on_(NapWord const& word) noexcept;
    // Changes the guess of the word after a wait that began.
    CRUCIBLE_COLD void note_cause_(NapWord const& word) const noexcept;
    // Marks the word when it has no mark, and gives the pauses after the mark to
    // turns_left_.  True when it marked the word.
    [[nodiscard]] CRUCIBLE_COLD bool marks_first_(NapWord const& word) noexcept;
    // The nap on the word after before_sleep(), cold as sleep is.
    template <AnswersForTheOutbox BeforeSleep>
    CRUCIBLE_COLD SpinPauses nap_after_(NapWord const& word, BeforeSleep before_sleep) noexcept {
        static_cast<void>(::foundation::linear::call_lent(before_sleep));
        return nap_on_(word);
    }
    // The two sleeps, which ask nothing of the outbox.  Only sleep and nap_after_ call them.
    CRUCIBLE_COLD SpinPauses sleep_at_most_(Nap longest) noexcept;
    CRUCIBLE_COLD SpinPauses nap_on_(NapWord const& word) noexcept;
    // Counts a sleep whose time passed, chooses the time of the next one between the least
    // and the most doublings, and gives the pauses that the sleep stands for.
    SpinPauses note_end_(Nap nap, NapEnd end, std::int8_t least, std::int8_t most) noexcept;

    SpinCourse course_{};
    std::uint32_t turns_left_ = 0;
    std::uint8_t sleeps_ = 0;
    // The doublings of the time of the first sleep, or its halvings below zero.
    std::int8_t doublings_ = 0;
    Stage stage_ = Stage::fresh;
    // True when each turn of the round is a long turn.
    bool is_long_ = false;
};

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
    // The wait for a start of the allocator: the one of its root
    // (src/foundation/alloc/Root.cpp), and the one of the spaces of its large
    // blocks.  The wait for the turn of such a space counts here too
    // (src/foundation/alloc/LargeBlocks.cpp).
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
    // const, so each turn runs the call that the gate judged.  A caller whose
    // context owns the right to doze can name the progress of the thread that it
    // waits for, and then its answer for the outbox.  A long wait then sleeps
    // while that progress stands still (long back-off).  Complexity: one read of
    // the predicate for each cap of turns at the cap, and one read of the counter
    // for each check_pauses turns of the budget of the process.
    template <class Domain, std::int64_t Most, class Predicate, class... LongWait>
        requires WaitPredicate<Predicate> && std::is_nothrow_copy_constructible_v<Predicate>
              && NoneOrALongWait<LongWait...>
    static void back_off_until(SpinSite site,
                               ::foundation::core::Backoff<::foundation::core::unit::Count<Domain>, 1, Most>& backoff,
                               Predicate& predicate, LongWait&... long_wait) noexcept {
        if (::foundation::linear::call_lent(predicate)) [[likely]]
            return;
        using Turns = ::foundation::core::Backoff<::foundation::core::unit::Count<Domain>, 1, Most>;
        backoff =
            back_off_with_the_core_counter_<Turns, Predicate, LongWait...>(site, backoff, predicate, long_wait...);
    }
    template <class Domain, std::int64_t Most, class Predicate, class... LongWait>
        requires StoringWaitBodies<Predicate, LongWait...>
    static void back_off_until(SpinSite, ::foundation::core::Backoff<::foundation::core::unit::Count<Domain>, 1, Most>&,
                               Predicate&, LongWait&...) = delete(CRUCIBLE_WAIT_BODY_REFUSAL);

    // The back-off with a counter of a test and the budget of the test, which
    // fake the time between two reads: the test door of the sign of a
    // back-off.
    template <class Counter, class Domain, std::int64_t Most, class Predicate, class... LongWait>
        requires SpinCounterSource<Counter> && WaitPredicate<Predicate> && NoneOrALongWait<LongWait...>
    static void
    back_off_until_with_counter(Counter& counter, WaitBudget const& budget, SpinSite site,
                                ::foundation::core::Backoff<::foundation::core::unit::Count<Domain>, 1, Most>& backoff,
                                Predicate& predicate, LongWait&... long_wait) noexcept {
        if (::foundation::linear::call_lent(predicate)) return;
        auto read = [&counter]() noexcept { return counter.read(); };
        back_off_(read, budget, site, backoff, predicate, long_wait...);
    }

    // Claims a lock of the form test and test-and-set (claim with a
    // back-off): try_claim takes the lock and gives true, or gives false,
    // and is_free reads that the lock is free with no write.  A first claim
    // that takes the lock reads no counter and keeps the frame of a test and
    // a return.  Else the claim backs off on is_free between two claims in
    // a cold function, which counts each sign for site.  The bodies of the long
    // part are those of back_off_until, and the progress is the holder of the
    // lock.  Complexity: one claim, and after a failed claim the back-off for
    // each later holder.
    template <class TryClaim, class IsFree, class... LongWait>
        requires WaitPredicate<TryClaim> && WaitPredicate<IsFree> && std::is_nothrow_copy_constructible_v<TryClaim>
              && std::is_nothrow_copy_constructible_v<IsFree> && NoneOrALongWait<LongWait...>
    static void claim_with_back_off(SpinSite site, TryClaim& try_claim, IsFree& is_free,
                                    LongWait&... long_wait) noexcept {
        if (::foundation::linear::call_lent(try_claim)) [[likely]]
            return;
        claim_after_a_back_off_<TryClaim, IsFree, LongWait...>(site, try_claim, is_free, long_wait...);
    }
    template <class TryClaim, class IsFree, class... LongWait>
        requires StoringWaitBodies<TryClaim, IsFree, LongWait...>
    static void claim_with_back_off(SpinSite, TryClaim&, IsFree&, LongWait&...) = delete(CRUCIBLE_WAIT_BODY_REFUSAL);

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
    template <class TryClaim, class IsFree, class... LongWait>
    CRUCIBLE_COLD static void claim_after_a_back_off_(SpinSite site, TryClaim try_claim, IsFree is_free,
                                                      LongWait... long_wait) noexcept {
        BackOffTurns backoff = BackOffTurns::first();
        do {
            if (!::foundation::linear::call_lent(is_free)) {
                backoff = back_off_with_the_core_counter_<BackOffTurns, IsFree, LongWait...>(site, backoff, is_free,
                                                                                             long_wait...);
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
    template <class Turns, class Predicate, class... LongWait>
    [[nodiscard]] CRUCIBLE_COLD static Turns
    back_off_with_the_core_counter_(SpinSite site, Turns backoff, Predicate predicate, LongWait... long_wait) noexcept {
        auto read = []() noexcept { return EngineCounter::read_(); };
        back_off_(read, detail::process_wait_facts.read_default_budget(), site, backoff, predicate, long_wait...);
        return backoff;
    }

    // The back-off after a first read that failed (back-off, sign of a
    // back-off).  The counter is read once each check_pauses turns of the
    // budget, over the rounds, and only when the budget reads the sign or the caller
    // names the bodies of a long part.
    template <class Read, class Turns, class Predicate, class... LongWait>
    static void back_off_(Read& read, WaitBudget const& budget, SpinSite site, Turns& backoff, Predicate& predicate,
                          LongWait&... long_wait) noexcept {
        constexpr bool can_sleep = sizeof...(LongWait) != 0;
        SpinArm const arm = spin_choice_of_process().plain;
        std::uint64_t const gap = budget.gap_ticks().raw();
        std::uint32_t const check = budget.check_pauses().raw();
        bool const has_sign = budget.has_sign();
        bool const has_counter = can_sleep || has_sign;
        std::uint64_t start = has_counter ? read() : 0;
        std::uint64_t last = start;
        std::uint32_t since_read = 0;
        bool is_long = false;
        Doze doze{};
        do {
            if constexpr (can_sleep) {
                if (is_long) {
                    is_long = false;
                    // The last look before a sleep reads after each turn (long back-off).
                    std::uint64_t const before = ::foundation::linear::call_lent(long_wait...[0]);
                    bool stands_still = true;
                    for (std::uint32_t turn = 0; turn < kLastLookTurns && stands_still; ++turn) {
                        spin_turn(arm);
                        if (::foundation::linear::call_lent(predicate)) return;
                        stands_still = ::foundation::linear::call_lent(long_wait...[0]) == before;
                    }
                    if (stands_still) {
                        // A new spin follows the sleep, with a read after its first turn.
                        static_cast<void>(doze.sleep(kLongestBackOffSleep, long_wait...[1]));
                        backoff = Turns::first();
                        start = read();
                        last = start;
                        since_read = 0;
                        continue;
                    }
                    // The awaited thread went on, so the time of the spin starts again.
                    start = last;
                }
            }
            for (std::int64_t turn = 0; turn < backoff.count().raw(); ++turn) {
                spin_turn(arm);
                if (has_counter && ++since_read == check) {
                    since_read = 0;
                    std::uint64_t const now = read();
                    if (has_sign && now - last > gap) [[unlikely]] {
                        count_sign_(site);
                        is_long = can_sleep;
                    }
                    last = now;
                }
            }
            Turns const next = backoff.doubled();
            if (can_sleep && next == backoff && last - start >= budget.spin_ticks().raw()) is_long = true;
            backoff = next;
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
        if (budget.spin_ticks().raw() == 0) return false;
        SpinArm const arm = spin_choice_of_process().plain;
        SpinCourse course{budget, read()};
        do {
            for (std::uint32_t turn = 0; turn < course.turns(); ++turn) {
                spin_turn(arm);
                if (course.is_long()) [[unlikely]]
                    run_cycles_between_pauses();
                if (predicate(lent...)) return true;
            }
        } while (course.goes_on(budget, read()));
        return false;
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
