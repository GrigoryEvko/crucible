#pragma once

// The spin budget of the base: a time in nanoseconds that bounds one spin,
// and the opaque deadline that the spin reads.
//
// Rate
//   A spin converts its budget to a deadline of the counter of
//   foundation/os/SpinHint.h one time, before the spin:
//
//     ticks = (nanoseconds * multiplier) >> shift
//
//   The rate of the process holds the multiplier and the shift.  The start-up
//   hook of src/fixy/os/SpinBudget.cpp computes them one time:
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
//   The multiplier is less than 2^32, and a budget is less than 2^32
//   nanoseconds, so the product fits in 64 bits, and the conversion has no
//   division.  The largest budget is about 4.3 seconds.  A rate of zero is
//   the rate before the hook, or the rate of a failed calibration.  It gives
//   a budget of zero ticks, so a spin ends at its first check and its caller
//   does the slower wait at once.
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
// Wait budget
//   wait_budget_of converts the facts of a host in nanoseconds to the wait
//   budget of foundation/os/WaitBudget.h in ticks, at a rate.  The conversion
//   reads no counter, so it takes no tag.  The engine of
//   foundation/os/WaitEngine.h reads the budget.
//
// Wait budget of the process
//   The wait budget of the process is the wait facts of the process at the
//   rate of the process, at each read.  A wait of the base that has no
//   budget of its own, such as the start gate of a thread or the futex wait
//   of a blocking lock, reads it at its start.  The read of a door of the
//   base has no gate, because the budget goes only to the engine, and
//   wait_budget_of_process gives it to a caller with the tag of Nondet.
//
// Wait facts of the process
//   One cell of the process holds the three facts, and the budgets read them
//   there.  The cell is one for each process (CRUCIBLE_PROCESS_WIDE), so each
//   library reads the same facts.  The start-up hook of the first library
//   measures two of them, after the rate, and the hook of a later library,
//   such as one that a dlopen loads, keeps them:
//     pause   the time of kPauseProbeTurns turns of the plain arm of the
//             process, at the rate
//     steal   the share of the steal time in the first line of /proc/stat,
//             since the boot, through the one parse of the file
//             (cpu_times_of_line and steal_share_of of fixy/os/HostReads.h)
//   The wake cost comes from three sources, in this order:
//     1. the host profile of the process (fixy/os/HostProfile.h), when it
//        holds a measured futex wake: its load writes the measure through
//        fix_wake_cost_from_profile (WakeSource::profile)
//     2. else one probe at the first start of a pipeline or of a pool: a
//        futex ping-pong of kWakeProbeRounds round trips between the starter
//        and a new thread, whose median it takes (fixy/os/WakeProbe.h).  The
//        probe never runs on the record path (WakeSource::probe)
//     3. else kDefaultWakeNanos of foundation/os/WaitBudget.h
//   A source writes the wake cost one time, and a source of a lower rank
//   never replaces it.  Each fact is an atomic word, so a write after the
//   start of other threads is safe, and a wait reads the facts at its start.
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

// The rate of the counter: ticks = (nanoseconds * multiplier) >> shift.
struct TickRate {
    std::uint32_t multiplier = 0;
    std::uint32_t shift = 0;

    [[nodiscard]] constexpr bool operator==(TickRate const& other) const noexcept = default;
};

namespace detail {

// The product of a count of ticks and a power of two of the shift.
__extension__ using WideTicks = unsigned __int128;

}  // namespace detail

// The rate of a counter that counted ticks in span.  The shift is the
// largest one, at most 63, that keeps the multiplier below 2^32, and the
// multiplier is rounded to the nearest integer.  Zero ticks, a span of zero,
// or a rate of 2^32 ticks or more in each nanosecond give the rate of zero.
// Complexity: at most 64 steps.
[[nodiscard]] constexpr TickRate tick_rate_of(CounterTicks ticks, SpanNanos span) noexcept {
    std::uint64_t const count = ticks.raw();
    std::uint64_t const nanoseconds = span.raw();
    if (count == 0 || nanoseconds == 0) return TickRate{};
    constexpr detail::WideTicks kMultiplierLimit = detail::WideTicks{1} << 32;
    for (std::uint32_t shift = 63;; --shift) {
        detail::WideTicks const scaled = detail::WideTicks{count} << shift;
        detail::WideTicks const multiplier = (scaled + nanoseconds / 2) / nanoseconds;
        if (multiplier < kMultiplierLimit) {
            return TickRate{.multiplier = static_cast<std::uint32_t>(multiplier), .shift = shift};
        }
        if (shift == 0) return TickRate{};
    }
}

// The ticks of budget at rate.  The product of a 32-bit budget and a 32-bit
// multiplier fits in 64 bits.
[[nodiscard]] constexpr CounterTicks ticks_of(TickRate rate, SpinBudget budget) noexcept {
    return CounterTicks{(std::uint64_t{budget.raw()} * rate.multiplier) >> rate.shift};
}

// The ticks of a time of a fact of a wait at rate.  A time of 2^32
// nanoseconds or more, about 4.3 seconds, counts as the largest budget.
[[nodiscard]] constexpr CounterTicks ticks_of(TickRate rate, ::foundation::os::WaitNanoseconds time) noexcept {
    std::uint64_t const nanoseconds = time.raw() < (std::uint64_t{1} << 32) ? time.raw() : ~std::uint32_t{0};
    return CounterTicks{(nanoseconds * rate.multiplier) >> rate.shift};
}

// The budget of a waiter from the facts of the host at rate (the wait budget
// of foundation/os/WaitBudget.h): the spin and the gap in ticks, and the
// pauses between two reads.  The rate of zero, before the start-up hook or
// after a failed calibration, gives no spin and no sign, so the waiter parks
// at once.
[[nodiscard]] constexpr ::foundation::os::WaitBudget wait_budget_of(::foundation::os::WaitFacts const& facts,
                                                                    TickRate rate) noexcept {
    return ::foundation::os::WaitBudget::of(ticks_of(rate, ::foundation::os::spin_nanoseconds_of(facts)),
                                            ::foundation::os::check_pauses_of(facts),
                                            ticks_of(rate, ::foundation::os::gap_nanoseconds_of(facts)));
}

namespace detail {

// The rate of the process, from the start-up hook (the rate), with no gate.
// SpinDeadline::after is its one caller.
[[nodiscard]] TickRate read_tick_rate_() noexcept;

}  // namespace detail

// The rate of the process, from the start-up hook (the rate).  The rate is a
// fact of the host, so the read takes the bare tag of Nondet.
[[nodiscard]] inline TickRate tick_rate_of_process(eff::cap::Nondet /*nondet*/) noexcept {
    return detail::read_tick_rate_();
}

// The nanoseconds of ticks at rate, the inverse of ticks_of: ticks times
// 2^shift over the multiplier, or no value at the rate of zero.  A time past
// the largest value counts as that value.
[[nodiscard]] constexpr ::foundation::core::Option<::foundation::os::WaitNanoseconds>
nanoseconds_of(TickRate rate, CounterTicks ticks) noexcept {
    using Time = ::foundation::core::Option<::foundation::os::WaitNanoseconds>;
    if (rate.multiplier == 0) return Time{};
    constexpr detail::WideTicks kLargest = ~std::uint64_t{0};
    detail::WideTicks const scaled = (detail::WideTicks{ticks.raw()} << rate.shift) / rate.multiplier;
    detail::WideTicks const clamped = scaled > kLargest ? kLargest : scaled;
    return Time::some(::foundation::os::WaitNanoseconds{static_cast<std::uint64_t>(clamped & kLargest)});
}

// The turns of the plain arm that the start-up hook times for the pause of
// the process (wait facts of the process).
inline constexpr std::uint32_t kPauseProbeTurns = 1024;

// The round trips of the probe of the wake cost (wait facts of the process).
inline constexpr std::uint32_t kWakeProbeRounds = 16;

// The source of the wake cost of the process, by rank (wait facts of the
// process): a source of a higher rank replaces one of a lower rank.
enum class WakeSource : std::uint32_t {
    none = 0,
    probe = 1,
    profile = 2,
};

namespace detail {

// The wait budget of the process (wait budget of the process), with no gate.
// A wait of the base reads it at its start and gives it only to the engine
// of foundation/os/WaitEngine.h, which gives no value of it to a caller.
[[nodiscard]] ::foundation::os::WaitBudget read_wait_budget_() noexcept;

// The wait facts of the process, with no gate (wait facts of the process).
[[nodiscard]] ::foundation::os::WaitFacts read_wait_facts_() noexcept;

// Writes the wake cost of the process from source, and gives the spin of the
// budget of the process again (wait facts of the process).  True when the
// write took: no source of the same or a higher rank wrote first.  The
// sources are the probe of fixy/os/WakeProbe.h and fix_wake_cost_from_profile
// below.
[[nodiscard]] bool fix_wake_cost_(WakeSource source, ::foundation::os::WaitNanoseconds wake) noexcept;

// True for the one caller that may probe the wake cost: the first caller,
// while no source wrote the wake cost (fixy/os/WakeProbe.h).
[[nodiscard]] bool claim_wake_probe_() noexcept;

}  // namespace detail

// The wait budget of the process: the wait facts of the process at the rate
// of the process.  Before the start-up hook of the rate, and after a failed
// calibration, the rate is zero and the budget is WaitBudget::zero(), so a
// wait then parks at once by design.  The budget is a fact of the host, so
// the read takes the bare tag of Nondet.
[[nodiscard]] inline ::foundation::os::WaitBudget wait_budget_of_process(eff::cap::Nondet /*nondet*/) noexcept {
    return detail::read_wait_budget_();
}

// The budget with a spin of at most cap: the spin of the budget or the cap,
// the less, with the check and the gap of the budget.  A cap of zero gives no
// spin, so the waiter parks at once.
[[nodiscard]] constexpr ::foundation::os::WaitBudget capped_spin_of(::foundation::os::WaitBudget const& budget,
                                                                    CounterTicks cap) noexcept {
    ::foundation::os::SpinCounterTicks const spin =
        budget.spin_ticks().raw() < cap.raw() ? budget.spin_ticks() : ::foundation::os::SpinCounterTicks{cap.raw()};
    return ::foundation::os::WaitBudget::of(spin, budget.check_pauses(), budget.gap_ticks());
}

// The wait budget of the process with a spin of at most cap, for a waiter
// that names a bound of its own, such as the policy SpinThenPark of
// fixy/concurrent/EventCount.h.  So the facts of the host shorten the spin,
// and the sign of a lost core ends it, but no spin passes the cap.  The
// budget is a fact of the host, so the read takes the bare tag of Nondet.
[[nodiscard]] inline ::foundation::os::WaitBudget wait_budget_capped_at(eff::cap::Nondet nondet,
                                                                        SpinBudget cap) noexcept {
    return capped_spin_of(wait_budget_of_process(nondet), ticks_of(tick_rate_of_process(nondet), cap));
}

// The wait facts of the process (wait facts of the process): each fact
// that a source measured, or none.  The facts are facts of the host, so the
// read takes the bare tag of Nondet.
[[nodiscard]] inline ::foundation::os::WaitFacts wait_facts_of_process(eff::cap::Nondet /*nondet*/) noexcept {
    return detail::read_wait_facts_();
}

// Writes the measured futex wake of the host profile of the process
// (futex_wake of fixy/os/HostProfile.h) as the wake cost of the process, the
// first source.  The load of the host profile of the process
// (load_host_topology of fixy/concurrent/ParallelismRule.h) calls it when the
// kept profile holds that measure.  True when the write took: no other
// profile wrote first.
[[nodiscard]] inline bool fix_wake_cost_from_profile(::foundation::os::WaitNanoseconds measured) noexcept {
    return detail::fix_wake_cost_(WakeSource::profile, measured);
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
    // counter or of the rate, so a policy of no spin, such as
    // SpinThenPark<0> of fixy/concurrent/EventCount.h, parks after one read
    // of its condition.
    [[nodiscard]] static SpinDeadline after(eff::cap::Nondet /*nondet*/, SpinBudget budget) noexcept {
        if (budget.raw() == 0) return passed();
        std::uint64_t end = 0;
        if (__builtin_add_overflow(::foundation::os::read_spin_counter(),
                                   ticks_of(detail::read_tick_rate_(), budget).raw(), &end)) {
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
// caller keeps the object as its own value.  Complexity: one call of the
// predicate and one read of the counter for each turn of the arm.
template <class Predicate, class... Lent>
    requires std::is_nothrow_invocable_r_v<bool, Predicate&, Lent&...>
          && ::foundation::linear::HoldsNoLinearValue<Predicate>
[[nodiscard]] bool spin_until(eff::cap::Nondet nondet, SpinDeadline const& deadline, Predicate&& predicate,
                              Lent&... lent) noexcept {
    ::foundation::os::SpinArm const arm = ::foundation::os::spin_choice_of_process().plain;
    for (;;) {
        if (::foundation::linear::call_lent(predicate, lent...)) return true;
        if (deadline.has_passed(nondet)) return false;
        ::foundation::os::spin_turn(arm);
    }
}

// A predicate that holds a linear value by value, or a reference that can
// consume one, binds to this overload, so the refusal gives its reason
// (LinearBody of foundation/core/DoorGates.h).
template <class Predicate, class... Lent>
    requires std::is_nothrow_invocable_r_v<bool, Predicate&, Lent&...> && ::foundation::core::LinearBody<Predicate>
void spin_until(eff::cap::Nondet nondet, SpinDeadline const& deadline, Predicate&& predicate,
                Lent&... lent) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

}  // namespace fixy::time
