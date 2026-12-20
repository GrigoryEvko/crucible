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
//   WaitEngine::back_off_until(backoff, predicate)
//                                  the spin with no park of a Div context
//
// Spin
//   The spin reads the predicate after each turn of the plain arm of the
//   process (spin_turn of foundation/os/SpinHint.h), and reads the counter
//   once each check_pauses turns of its budget.  The spin ends at the first
//   predicate that holds, when the counter shows the spin ticks of the budget
//   past its start, or when two reads of the counter lie more than the gap of
//   the budget apart: the sign that the waiter lost its core.  A budget of no
//   spin ticks reads the predicate one time and no counter, so a waiter with
//   the zero budget parks at once.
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
//   a lock, keeps its rate for the next spin.
//
// Counter with no tag
//   Each other read of the counter of the base takes the bare tag of Nondet
//   (fixy/os/SpinBudget.h), because its value can reach a result.  The read
//   of the engine takes no tag, so that a wait of a context with no Nondet
//   reads the sign too.  It is sound, because the read is private to the
//   engine (EngineCounter), it gives no tick value to any caller, and
//   the engine uses it only to choose between its own arms: one more turn,
//   or the end of the spin.  The back-off reads no counter.  The result of
//   a wait is the outcome of its predicate and of the park of the caller, so
//   no value of the counter reaches a computed result, which is the purpose
//   of the rule of Nondet (neg_os_wait_engine_counter_read_outside_the_engine).
//   A park that writes a flag of its own learns that a spin ended.  No park of
//   a wait of the base writes one.
//
// Bodies
//   The predicate and the park are objects that the caller names: the doors
//   take them by a reference that is not const, so no temporary binds, and
//   the rule must-consume reads each such object in its caller.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/Backoff.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/SpinHint.h>
#include <foundation/os/WaitBudget.h>

#include <concepts>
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

// The read of the counter of the core with no tag of Nondet (counter with
// no tag).  Its read is private, and its one reader is the engine.
class EngineCounter final : ::foundation::NoObject<EngineCounter> {
    friend class ::foundation::os::WaitEngine;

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
// (LentCall of foundation/Linear.h).  The park and the forms with a lent
// object hold the same rule.
template <class Predicate>
concept WaitPredicate = ::foundation::linear::LentNothrowCallTo<bool, Predicate&>;

// A park of a wait: a call with no argument that gives a ParkOutcome.
template <class Park>
concept WaitPark = ::foundation::linear::LentNothrowCallTo<ParkOutcome, Park&>;

// A predicate and a park of a wait that borrow one object of the caller: a
// call with a reference to the LENT object (lent).
template <class Predicate, class Lent>
concept LentWaitPredicate = ::foundation::linear::LentNothrowCallTo<bool, Predicate&, Lent&>;
template <class Park, class Lent>
concept LentWaitPark = ::foundation::linear::LentNothrowCallTo<ParkOutcome, Park&, Lent&>;

// The most turns between two reads of a spin with no park (back-off).
inline constexpr std::int64_t kMostBackOffTurns = 128;

// The domain of a count of the turns of a back-off.
struct BackOffTurnDomain final {};

// The turns between two reads of a spin with no park: one at the first read,
// and twice as many after each read that finds the predicate false, up to
// kMostBackOffTurns (back-off).
using BackOffTurns =
    ::foundation::core::Backoff<::foundation::core::unit::Count<BackOffTurnDomain>, 1, kMostBackOffTurns>;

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
    // read that finds the predicate false (back-off).  Complexity: one read
    // of the predicate for each kMostBackOffTurns turns at the cap.
    template <class Predicate>
        requires WaitPredicate<Predicate>
    static void back_off_until(BackOffTurns& backoff, Predicate& predicate) noexcept {
        if (predicate()) return;
        SpinArm const arm = spin_choice_of_process().plain;
        do {
            for (std::int64_t turn = 0; turn < backoff.count().raw(); ++turn) {
                spin_turn(arm);
            }
            backoff = backoff.doubled();
        } while (!predicate());
    }

private:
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
        for (;;) {
            for (std::uint32_t turn = 0; turn < check; ++turn) {
                spin_turn(arm);
                if (predicate(lent...)) return true;
            }
            std::uint64_t const now = read();
            if (gap != 0 && now - last > gap) [[unlikely]] {
                return false;
            }
            if (now - start >= spin) return false;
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

}  // namespace foundation::os
