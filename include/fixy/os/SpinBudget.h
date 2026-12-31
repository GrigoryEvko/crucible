#pragma once

// The spin budget of the base: a time in nanoseconds that bounds one spin,
// and the opaque deadline that the spin reads.
//
// Rate
//   A spin converts its budget to a deadline of the counter of
//   foundation/os/SpinHint.h one time, before the spin, at the rate of the
//   process (TickRate and the rate of foundation/os/WaitBudget.h).  The
//   start-up hook of src/fixy/os/SpinBudget.cpp computes the rate one time
//   for each process, and the hook of a later library keeps it:
//     aarch64           from CNTFRQ_EL0, the rate of the counter
//     x86_64, Intel     from CPUID leaf 0x15, when its three words are not
//                       zero and the core runs on no hypervisor
//     each other core   from a calibration against CLOCK_MONOTONIC through
//                       the clock door of fixy/os/MonotonicClock.h
//   The calibration takes two samples about 100 microseconds apart.  Each
//   sample reads the counter before and after one read of the clock, takes
//   the middle of the two counter reads, and keeps the narrowest of some such
//   brackets.  An AMD core and a virtual machine take the calibration, because
//   leaf 0x15 is absent there or does not give the rate of the guest.
//
//   A budget is less than 2^32 nanoseconds, about 4.3 seconds, so its
//   conversion fits in 64 bits.  A rate of zero is the rate before the hook,
//   or the rate of a failed calibration.  It gives a budget of zero ticks, so
//   a spin ends at its first check and its caller does the slower wait at
//   once.
//
// Deadline
//   SpinDeadline holds a value of the counter.  It gives only has_passed():
//   no count of ticks, no compare and no text.  So no result of a
//   computation can read the time of the counter through a deadline.
//
// Gate
//   The counter changes from run to run, so each read of it reads a source of
//   nondeterminism.  SpinDeadline::after, has_passed() and the two forms each
//   read the counter, and each takes the bare tag of Nondet, as the read of a
//   clock reader of fixy/os/Time.h does.  Only a context whose row holds
//   Nondet gives the tag, through extract_bare_from_ctx.  So a deadline that a
//   reference takes into a body with no Nondet does not read the counter
//   there.  A foreground, replay or kernel context holds no Nondet and takes
//   no deadline: the hot path keeps CRUCIBLE_SPIN_PAUSE of
//   foundation/Platform.h.
//
// Determinism
//   A budget only chooses between a spin and the slower wait after it, such
//   as a park.  Each of the two waits ends at the same event and gives the
//   same value, so the result of the wait does not depend on the budget, on
//   the rate or on the counter.  A caller whose answer depends on the end of
//   a spin states it with its own tag of Nondet.  A thread that moves to a
//   different core during a spin reads the counter of that core.  The
//   counters of the cores of one host agree to a small amount, so the move
//   changes the length of one spin by that amount.
//
// Forms
//   spin_while_equal waits on a word with the word arm of the process.
//   spin_until waits on a predicate with the plain arm of the process.  Each
//   form ends at the deadline, and its caller then does the slower wait.
//
// Wait facts of the process
//   The facts of the process of foundation/os/WaitBudget.h hold the rate and
//   the three facts.  Each wait that states its time reads the rate and the
//   pause there at its start, and the roster of a pool reads the budget of the
//   measured wake cost.  This file names the one door of
//   their writes (WaitFactsDoor), and its sources are the start-up hook, the
//   probe and the load of the host profile.  The start-up hook of the first
//   library measures two of the facts, after the rate, and the hook of a
//   later library, such as one that a dlopen loads, keeps them:
//     pause   the time of kPauseProbeTurns turns of the plain arm of the
//             process, at the rate
//     steal   the share of the steal time in the first line of /proc/stat,
//             since the boot, through the one parse of the file
//             (cpu_times_of_line and steal_share_of of fixy/os/HostReads.h)
//   The wake cost comes from three sources, in this order:
//     1. the host profile of the process (fixy/os/HostProfile.h), when it
//        holds a measured futex wake: its load writes the measure through
//        fix_wake_cost_from_profile (WakeSource::profile)
//     2. else one probe at the first start of a pipeline: a
//        futex ping-pong of kWakeProbeRounds round trips between the starter
//        and a new thread, whose median it takes (fixy/os/WakeProbe.h).  The
//        probe never runs on the record path (WakeSource::probe)
//     3. else kDefaultWakeNanos of foundation/os/WaitBudget.h, or the time that
//        the wait names in its place, as a pool does (wait_budget_capped_at)
//   A source writes the wake cost one time, and a source of a lower rank
//   never replaces it.
//
// This header is in the layer X3_os of utils/rule-table.txt.  The door file
// is src/fixy/os/SpinBudget.cpp.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/SpinHint.h>
#include <foundation/os/WaitBudget.h>

#include <cstdint>
#include <type_traits>

namespace fixy::time {

namespace eff = ::foundation::effects;

// A time that bounds one spin.  The 32 bits bound it to about 4.3 seconds
// (the rate).
using SpinBudget = ::foundation::core::Quantity<::foundation::core::unit::Nanosecond, std::uint32_t>;

// A count of ticks of the counter of the core.
using CounterTicks = ::foundation::core::Quantity<::foundation::core::unit::Cycle, std::uint64_t>;

// A span of time in nanoseconds: the length of a calibration.  It is the type
// that ClockSource::elapsed_since gives.
using SpanNanos = ::foundation::core::Quantity<::foundation::core::unit::Nanosecond, std::uint64_t>;

// The ticks of budget at rate (the rate).  The product of a 32-bit budget
// and a 32-bit multiplier fits in 64 bits.
[[nodiscard]] constexpr CounterTicks ticks_of(::foundation::os::TickRate rate, SpinBudget budget) noexcept {
    return CounterTicks{(std::uint64_t{budget.raw()} * rate.multiplier) >> rate.shift};
}

// The turns of the plain arm that the start-up hook times for the pause of
// the process (wait facts of the process).
inline constexpr std::uint32_t kPauseProbeTurns = 1024;

// The round trips of the probe of the wake cost (wait facts of the process).
inline constexpr std::uint32_t kWakeProbeRounds = 16;

namespace detail {

// Writes the wake cost of the process from source through the door of the
// facts of the process (wait facts of the process), so the budget of the
// process spins that wake cost from the next read.  True when the write
// took: no source of the same or a higher rank wrote first.  The sources are
// the probe of fixy/os/WakeProbe.h and fix_wake_cost_from_profile below.
[[nodiscard]] bool fix_wake_cost_(::foundation::os::WakeSource source, ::foundation::os::WaitNanoseconds wake) noexcept;

// True for the one caller that may probe the wake cost: the first caller,
// while no source wrote the wake cost (fixy/os/WakeProbe.h).
[[nodiscard]] bool claim_wake_probe_() noexcept;

// Writes the default spin of the process (default spin of
// foundation/os/WaitBudget.h), for fix_default_spin of fixy/concurrent/EventCount.h.
// True for the first call, and a later call writes nothing.
[[nodiscard]] bool fix_default_spin_(::foundation::os::SpinTime time) noexcept;

// Reads the CPU allowance of the process when no call read it before (CPU limit of
// fixy/os/Cgroup.h).  The mint of a conversation calls it, so a program with no
// conversation reads no file for it.  Two calls that race can both read, and the first
// write wins.  Complexity: one load, and the first call reads some small files.
void settle_cpu_allowance_() noexcept;

}  // namespace detail

// The budget with a spin of at most cap: the spin of the budget or the cap,
// the less, with the check and the gap of the budget.  A cap of zero gives no
// spin, so the waiter parks at once.
[[nodiscard]] constexpr ::foundation::os::WaitBudget capped_spin_of(::foundation::os::WaitBudget const& budget,
                                                                    CounterTicks cap) noexcept {
    ::foundation::os::SpinCounterTicks const spin =
        budget.spin_ticks().raw() < cap.raw() ? budget.spin_ticks() : ::foundation::os::SpinCounterTicks{cap.raw()};
    return ::foundation::os::WaitBudget::of(spin, budget.check_pauses(), budget.gap_ticks());
}

// The wait budget of the measured facts of the process with a spin of at most
// cap, for the roster of a pool (fixy/concurrent/WorkerPool.h).  In a process
// whose wake cost no source measured, the budget takes unknown_wake in its place.
// So the facts of the host shorten the spin, and the sign of a lost core ends it,
// but no spin passes the cap.  A wait that states its time takes
// stated_budget_of_process of foundation/os/WaitBudget.h, which no fact shortens.
// The budget is a fact of the host, so the read takes the bare tag of Nondet.
[[nodiscard]] inline ::foundation::os::WaitBudget
wait_budget_capped_at(eff::cap::Nondet nondet, SpinBudget cap,
                      ::foundation::os::WaitNanoseconds unknown_wake) noexcept {
    ::foundation::os::WaitFacts facts = ::foundation::os::wait_facts_of_process(nondet);
    ::foundation::os::TickRate const rate = ::foundation::os::tick_rate_of_process(nondet);
    if (facts.wake.is_none()) facts.wake = ::foundation::core::some(unknown_wake);
    return capped_spin_of(::foundation::os::wait_budget_of(facts, rate), ticks_of(rate, cap));
}

// Writes the measured futex wake of the host profile of the process
// (futex_wake of fixy/os/HostProfile.h) as the wake cost of the process, the
// first source.  The load of the host profile of the process
// (load_host_topology of fixy/concurrent/ParallelismRule.h) calls it when the
// kept profile holds that measure.  True when the write took: no other
// profile wrote first.
[[nodiscard]] inline bool fix_wake_cost_from_profile(::foundation::os::WaitNanoseconds measured) noexcept {
    return detail::fix_wake_cost_(::foundation::os::WakeSource::profile, measured);
}

class SpinDeadline;

[[nodiscard]] ::foundation::os::SpinEnd spin_while_equal(eff::cap::Nondet nondet,
                                                         ::foundation::core::Atomic<std::uint32_t> const& word,
                                                         std::uint32_t expected, SpinDeadline const& deadline) noexcept;

// The end of a spin (the deadline).
class SpinDeadline {
public:
    // The deadline budget after now.  A sum past the last value of the
    // counter gives the last value.  The read takes the bare tag of Nondet
    // (the gate).  A budget of zero gives passed() with no read of the
    // counter or of the rate, so a waiter with no spin goes on after one read
    // of its condition.
    [[nodiscard]] static SpinDeadline after(eff::cap::Nondet nondet, SpinBudget budget) noexcept {
        if (budget.raw() == 0) return passed();
        std::uint64_t end = 0;
        if (__builtin_add_overflow(::foundation::os::read_spin_counter(),
                                   ticks_of(::foundation::os::tick_rate_of_process(nondet), budget).raw(), &end)) {
            end = ~std::uint64_t{0};
        }
        return SpinDeadline{end};
    }

    // A deadline that has passed, with no read of the counter.  A spin that
    // starts its budget at its first check holds one before that check.
    [[nodiscard]] static constexpr SpinDeadline passed() noexcept { return SpinDeadline{0}; }

    // True when the counter is at the deadline or past it.  The read takes
    // the bare tag of Nondet (the gate).  The deadline of passed() is the
    // value zero, which each value of the counter passes, so its check reads
    // no counter.
    [[nodiscard]] bool has_passed(eff::cap::Nondet /*nondet*/) const noexcept {
        return ticks_ == 0 || ::foundation::os::read_spin_counter() >= ticks_;
    }

private:
    explicit constexpr SpinDeadline(std::uint64_t ticks) noexcept : ticks_{ticks} {}

    friend ::foundation::os::SpinEnd spin_while_equal(eff::cap::Nondet nondet,
                                                      ::foundation::core::Atomic<std::uint32_t> const& word,
                                                      std::uint32_t expected, SpinDeadline const& deadline) noexcept;

    std::uint64_t ticks_ = 0;
    // No byte route builds a deadline, so each deadline comes from a read of
    // the counter or from passed().
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Waits with the word arm of the process until word holds a value other than
// expected, or until deadline passes (the forms).  The wait reads the counter,
// so it takes the bare tag of Nondet.
[[nodiscard]] inline ::foundation::os::SpinEnd spin_while_equal(eff::cap::Nondet /*nondet*/,
                                                                ::foundation::core::Atomic<std::uint32_t> const& word,
                                                                std::uint32_t expected,
                                                                SpinDeadline const& deadline) noexcept {
    return ::foundation::os::wait_for_change(word, expected, deadline.ticks_,
                                             ::foundation::os::spin_choice_of_process().word);
}

// Spins with the plain arm of the process until predicate gives true, or
// until deadline passes.  True when the predicate gave true.  The predicate
// runs before each check of the deadline, so a predicate that holds at the
// start gives true with each deadline.  The spin calls the predicate many
// times with no consume, so the predicate holds no linear value by value
// (HoldsNoLinearValue of foundation/Linear.h).  Each object of LENT goes to
// each call of the predicate by reference.  A predicate that must reach a
// linear object of its caller takes the object as a parameter there, and the
// caller keeps the object as its own value.  No object of LENT and no capture of
// the predicate can keep a borrow of a local of the predicate past one call
// (LentArgument of foundation/core/CaptureStore.h and RepeatGates of
// foundation/core/DoorGates.h).
// Complexity: one call of the predicate and one read of the counter for each
// turn of the arm.
template <class Predicate, class... Lent>
    requires(::foundation::core::LentArgument<Lent&> && ...)
         && ::foundation::linear::LentNothrowCallTo<bool, Predicate&, Lent&...>
         && ::foundation::core::RepeatGates<Predicate, Lent&...>
[[nodiscard]] bool spin_until(eff::cap::Nondet nondet, SpinDeadline const& deadline, Predicate&& predicate,
                              Lent&... lent) noexcept {
    ::foundation::os::SpinArm const arm = ::foundation::os::spin_choice_of_process().plain;
    ::foundation::core::repeat_body_t<Predicate, Lent&...>& holds = predicate;
    for (;;) {
        if (::foundation::linear::call_lent(holds, lent...)) return true;
        if (deadline.has_passed(nondet)) return false;
        ::foundation::os::spin_turn(arm);
    }
}

// A predicate that holds a linear value by value, or a reference that can
// consume one, binds to this overload, so the refusal gives its reason
// (LinearBody of foundation/core/DoorGates.h).  The overload tests no call,
// as the twin of call_lent does.
template <class Predicate, class... Lent>
    requires ::foundation::core::LinearBody<Predicate>
void spin_until(eff::cap::Nondet nondet, SpinDeadline const& deadline, Predicate&& predicate,
                Lent&... lent) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A predicate that keeps a borrow past its call binds to this overload, so the
// refusal gives its reason (StoringRepeatBody of foundation/core/DoorGates.h).
template <class Predicate, class... Lent>
    requires ::foundation::core::StoringRepeatBody<Predicate, Lent&...>
              && ::foundation::linear::LentNothrowCallTo<bool, Predicate&, Lent&...>
void spin_until(eff::cap::Nondet nondet, SpinDeadline const& deadline, Predicate&& predicate,
                Lent&... lent) = delete(CRUCIBLE_WAIT_BODY_REFUSAL);

}  // namespace fixy::time
