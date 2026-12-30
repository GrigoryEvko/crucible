#pragma once

// The wait budget of the base: the time that one wait spins before it parks,
// the pauses between two reads of the counter of the core, and the gap
// between two reads that means the waiter lost its core.
//
//   SpinCounterTicks       a count of ticks of the counter of the core
//                          (read_spin_counter of foundation/os/SpinHint.h)
//   SpinPauses             a count of turns of the plain arm, a pause on
//                          x86_64
//   WaitBudget             the three facts of one waiter, fixed when the
//                          waiter is built
//   WaitBudget::zero()     the budget of a waiter that knows no fact: no
//                          spin and no sign of a lost core
//   WaitBudget::of(spin, check, gap)
//                          the budget of the three facts, with the pauses
//                          between two reads clamped to their range
//   WaitFacts              the measured facts of the host, each one or none:
//                          the cost of one park and its wake, the cost of
//                          one pause, and the share of the time that the
//                          host takes away (the steal)
//   spin_nanoseconds_of(facts), check_pauses_of(facts)
//                          the spin of the measured rule in nanoseconds, and
//                          the pauses between two reads of the counter
//   WakeWeight             the count of wake costs that a waiter spins when
//                          its waker pays the wake
//   weighted_by(facts, weight)
//                          the facts of such a waiter: the wake cost times
//                          the weight
//   TickRate               the rate of the counter of the core (rate)
//   tick_rate_of(ticks, span), ticks_of(rate, time), nanoseconds_of(rate, ticks)
//                          the rate of a count of ticks in a span, and the
//                          two conversions at a rate
//   wait_budget_of(facts, rate)
//                          the budget of the facts at a rate
//   SpinTime, 1_ns, 500_us, 2_ms
//                          the time that a wait states for its spin, as a
//                          constant with its unit or as a template argument
//                          (stated time)
//   kShortSpin             the spin of a wait behind a short holder
//   kDefaultSpin           the spin of a wait that states no time, in a program
//                          that sets none (default spin)
//   kDozeSpin              the same for a wait that dozes, such as the wait of a
//                          side of a conversation (default spin)
//   stated_budget_of(time, facts, rate)
//                          the budget of a wait that states its time
//   RateCell               a rate that its first writer fixes
//   ProcessWaitFacts       the rate and the facts of the process, in one
//                          object for each process (facts of the process)
//   tick_rate_of_process(nondet), wait_facts_of_process(nondet),
//   wait_budget_of_process(nondet), stated_budget_of_process(nondet, time),
//   default_budget_of_process(nondet), doze_budget_of_process(nondet),
//   cpu_allowance_of_process(nondet)
//                          the reads of that object, with the tag of Nondet
//   CpuAllowance, doze_spin_of(allowance)
//                          whether a CPU limit holds the process, and the spin of
//                          a doze then (default spin)
//
// Stated time
//   A wait states the time that it spins before it parks, as a SpinTime.  The
//   spin takes at least this time, and about one turn more (rounds of
//   foundation/os/WaitEngine.h).  No fact of the host makes the time shorter or
//   longer.  Only a predicate that holds, the deadline of the wait or the sign of
//   a lost core ends the spin earlier.  So a path knows its spin in advance, and
//   the time is a constant of the code, of at most 10 milliseconds
//   (kLongestSpin).  A time of zero parks at once.  A longer spin sees an event
//   with no wake, for the time of a core.  kShortSpin, 10 microseconds, is
//   about the cost of one park and its wake, so a wait behind a short holder,
//   such as the one of a lock, costs at most two times the best choice.
//
//   A wait in a context with no park, such as the spin of a lock of a Div
//   context, does not spin by a budget: it backs off with back_off_until of
//   foundation/os/WaitEngine.h, which reads only the gap and the check of
//   a budget of the process for the count of the sign.
//
// Default spin
//   A wait that states no time takes the default spin of the process.  It is
//   kDefaultSpin, or the time that the program sets one time at its start
//   (fix_default_spin of fixy/concurrent/EventCount.h).  For a wait that dozes,
//   it is kDozeSpin in a process that can use each CPU of its mask, and
//   kDefaultSpin in a process with a CPU limit.  The statement at the wait wins
//   over the setting of the program, and the setting wins over the constants.
//   So one call changes each wait that states no time.
//
// Measured rule
//   A waiter can also take the budget of the measured facts.  It
//   spins while it has cost less than one park and its wake, and then it
//   parks: the bound of two of the ski-rental problem.  So the spin of that
//   budget is the cost of a park and a wake, and a high steal share shortens
//   it: spin = wake * (1000 - steal) / 1000, with the steal in thousandths.
//   The roster of a pool takes it (fixy/concurrent/SleepRoster.h).
//
// Wake weight
//   The bound of two holds for the cost of the waiter, and the waiter pays
//   the park.  The wake falls on the waker: a notify that finds the waiter
//   parked makes the futex call.  When the waker runs a hot path, such as the
//   record of an op, its time costs more than the time of a waiter on a core
//   of its own.  Such a waiter spins weight wake costs (weighted_by), so a
//   waker whose events come some wake costs apart finds the waiter awake.
//
// Reads of the counter
//   A spin reads the counter at the latest after check_pauses pauses.  The
//   pauses aim at one read in each microsecond, kTargetCheckNanos / pause,
//   clamped to kLeastCheckPauses and kMostCheckPauses, so the cost of the reads
//   is the same on a host with a fast pause and on a host with a slow one.
//
// Sign of a lost core
//   Two reads of the counter more than the gap apart mean that the waiter
//   did not run between them: the scheduler gave its core to another thread.
//   The spin of the engine then ends at once, and the wait parks, because its
//   partner can wait for that core.  The gap is kLostCoreNanos, 250
//   microseconds.  It lies between two times.  A hypervisor that stops a
//   virtual core for a moment takes about 40 microseconds, and that is no
//   sign (long part of foundation/os/WaitEngine.h).  Another thread keeps the
//   core for a slice of the scheduler, about 2.8 milliseconds on Linux.  Both
//   times are from a host with an EPYC 9754 under KVM.
//
// Unknown facts
//   A fact that the host gives no measure of takes its default: the wake
//   cost kDefaultWakeNanos and the pause cost kDefaultPauseNanos, and no
//   steal.  So a spin never passes the default wake cost on a host that
//   measured nothing.  A budget in ticks needs the rate of the counter, which
//   only the start-up hook knows, so a budget made before the hook has no
//   spin and no sign, and its wait parks at once by design.
//
// Rate
//   A budget converts a time in nanoseconds to ticks of the counter at the
//   rate of the counter, one time, when the waiter is built:
//
//     ticks = (nanoseconds * multiplier) >> shift
//
//   The multiplier is less than 2^32, and a time of a budget counts as at
//   most 2^32 - 1 nanoseconds, so the product fits in 64 bits, and the
//   conversion has no division.  A rate of zero is the rate before the
//   start-up hook, or the rate of a failed calibration.  It gives zero ticks,
//   so a spin ends at its first check and its waiter parks at once.  The
//   start-up hook of src/fixy/os/SpinBudget.cpp measures the rate of the
//   process (fixy/os/SpinBudget.h).
//
// Facts of the process
//   One object, ProcessWaitFacts, holds the rate and the three facts of the
//   process, and each budget of the process reads them there.  It is one for
//   each process (CRUCIBLE_PROCESS_WIDE), so each library reads the same
//   facts.  Each fact is an atomic word, so a write after the start of other
//   threads is safe, and a wait reads the facts at its start.
//
//   The first writer of the rate, of the pause and of the steal fixes it
//   with a compare-and-swap from zero, and a later writer keeps the value of
//   the first.  So no value changes after a reader read it.  The start-up
//   hook of a library reads the rate first, and it calibrates only when the
//   object holds no rate (RateCell::settle).  Two hooks that run at the same
//   time can both calibrate, and the one that loses the swap takes the rate
//   of the winner.  A wake cost of a higher rank replaces one of a lower rank
//   (WakeSource).
//
//   This layer names no type of fixy, so the door of the writes,
//   WaitFactsDoor, has no definition here.  Its one definition is in
//   src/fixy/os/SpinBudget.cpp, so only the code of that file writes the
//   object: the start-up hook, the probe of the wake cost and the load of the
//   host profile.  A read takes the bare tag of Nondet, because the facts
//   change from host to host.  A wait of the base that holds no tag, such as
//   the start gate of a thread, reads the object with no gate, and it gives
//   the budget only to the engine of foundation/os/WaitEngine.h.
//
// A budget changes only the time of a wait, and each wait ends at the same
// event with the same value, so no result depends on a budget.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  Its door
// file src/foundation/os/WaitBudget.cpp holds the reads and the writes of
// the facts of the process.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/WideShift.h>

#include <cstdint>
#include <type_traits>

namespace foundation::os {

// A count of ticks of the counter of the core.
using SpinCounterTicks = ::foundation::core::Quantity<::foundation::core::unit::Cycle, std::uint64_t>;

// The domain of a count of pauses.
struct SpinPauseDomain final {};

// A count of turns of the plain arm of the process (spin_turn of
// foundation/os/SpinHint.h): a pause on x86_64.
using SpinPauses = ::foundation::core::CountOf<SpinPauseDomain, std::uint32_t>;

// A time in nanoseconds of a fact of a wait.
using WaitNanoseconds = ::foundation::core::Quantity<::foundation::core::unit::Nanosecond, std::uint64_t>;

// The time between two reads of the counter that a spin aims at, and the
// range of the pauses between two reads (reads of the counter).
inline constexpr WaitNanoseconds kTargetCheckNanos{std::uint64_t{1000}};
inline constexpr SpinPauses kLeastCheckPauses{std::uint32_t{8}};
inline constexpr SpinPauses kMostCheckPauses{std::uint32_t{512}};

// The gap between two reads of the counter past which the waiter lost its core
// (sign of a lost core).
inline constexpr WaitNanoseconds kLostCoreNanos{std::uint64_t{250000}};

// The time that a wait states for its spin (stated time).  The class is
// structural, so a time is also a template argument: SpinFor of
// fixy/concurrent/EventCount.h holds it.  Only a literal gives a time that is not
// zero, such as 500_us, and it names the unit, so a bare number is no time.  A
// time past kLongestSpin does not compile: no path has a reason to hold its core
// for longer, and such a time mostly has the wrong unit.  The time of a default is
// zero, and a wait with it parks at once.  A file opens a literal with a
// using-declaration, such as using ::fixy::concurrent::operator""_us.
struct SpinTime final {
    std::uint32_t const nanoseconds = 0;

    // The most nanoseconds of a time, 10 milliseconds.
    static constexpr std::uint64_t kMostNanoseconds = 10000000;

    constexpr SpinTime() noexcept = default;

    [[nodiscard]] friend constexpr bool operator==(SpinTime, SpinTime) noexcept = default;

    [[nodiscard]] friend consteval SpinTime operator""_ns(unsigned long long count) noexcept {
        return scaled_(count, 1);
    }
    [[nodiscard]] friend consteval SpinTime operator""_us(unsigned long long count) noexcept {
        return scaled_(count, 1000);
    }
    [[nodiscard]] friend consteval SpinTime operator""_ms(unsigned long long count) noexcept {
        return scaled_(count, 1000000);
    }

private:
    explicit consteval SpinTime(std::uint32_t count) noexcept : nanoseconds{count} {}

    // The product of the count and the nanoseconds of its unit.  A product past the
    // most ends the constant evaluation with its reason.
    [[nodiscard]] static consteval SpinTime scaled_(std::uint64_t count, std::uint64_t unit) noexcept {
        return SpinTime{
            (count > kMostNanoseconds / unit ? ::foundation::core::Option<std::uint32_t>{}
                                             : ::foundation::core::narrow<std::uint32_t>(count * unit))
                .expect("a wait spins for at most 10 milliseconds and then sleeps, so read the unit again")};
    }
};

[[nodiscard]] consteval SpinTime operator""_ns(unsigned long long count) noexcept;
[[nodiscard]] consteval SpinTime operator""_us(unsigned long long count) noexcept;
[[nodiscard]] consteval SpinTime operator""_ms(unsigned long long count) noexcept;

// The longest time that a wait can state (stated time).
inline constexpr SpinTime kLongestSpin = 10_ms;

// The spin of a wait behind a short holder: about the cost of one park and its
// wake (stated time).
inline constexpr SpinTime kShortSpin = 10_us;

// The spin of a wait that states no time, in a program that sets none (default
// spin).  It is 10 microseconds by a measurement of whole programs on an EPYC 9754.
// With a quota of 4 CPUs, the p99 of a server is 0.6 ms with this spin, and 53 ms or
// more with a spin of 50 us or more.  With two threads for each core, short loops
// take 1.7 times as long with 50 us, and 19 times as long with 2.5 ms.  A longer spin
// wins only where each thread has a core of its own: an item of a pipeline then takes
// 1.2 us and not 16 us.  Such a path states its time.
inline constexpr SpinTime kDefaultSpin = 10_us;

// The spin of a doze (foundation/os/WaitEngine.h) in a program that sets no default
// spin.  Each side of a conversation dozes while it waits.  It is 50 microseconds by a
// measurement of 1,000 questions, each with an answer, on an EPYC 9754 under KVM.  The
// sleep and the wake cost 10 to 24 us there.  With a spin of 10 us, answers of 20 us took
// 1.35 times as long as with a spin that never ends, and the waiting side used more time
// of its core.  With 50 us, each answer that takes less than 50 us comes as early as with
// a spin that never ends, and a later one comes 10 to 24 us later.
//
// The spin costs time where a process has too few cores.  A server of 16 conversations
// with a quota of 4 CPUs, half of them for work of about 20 us a request, uses up its quota
// with each spin.  The p99 of a request is then 438 ms with 50 us, 165 ms with 10 us, and
// 888 ms with a spin that never ends.  So a process with a CPU limit takes kDefaultSpin in
// place of it (doze_spin_of).  A program with more busy threads than cores and no limit can
// state a shorter time for all of its waits at its start (fix_default_spin of
// fixy/concurrent/EventCount.h).
inline constexpr SpinTime kDozeSpin = 50_us;

// The CPU time that a process can take: each CPU of its mask at all times, or less,
// because its cgroup or one above it has a CPU limit (facts of the process).
enum class CpuAllowance : std::uint8_t {
    each_cpu = 0,
    limited = 1,
};

// The spin of a doze of a process with the allowance, in a program that sets no
// default spin.
[[nodiscard]] constexpr SpinTime doze_spin_of(CpuAllowance allowance) noexcept {
    return allowance == CpuAllowance::limited ? kDefaultSpin : kDozeSpin;
}

// The defaults of a fact that the host gives no measure of (unknown facts):
// the cost of a park and its wake, and the cost of one pause.
inline constexpr WaitNanoseconds kDefaultWakeNanos{std::uint64_t{3000}};
inline constexpr WaitNanoseconds kDefaultPauseNanos{std::uint64_t{40}};

// The domain of the steal share, and its count in thousandths of the time.
struct StealShareDomain final {};
using StealShare = ::foundation::core::CountOf<StealShareDomain, std::uint32_t>;
inline constexpr StealShare kWholeShare{std::uint32_t{1000}};

namespace detail {

// The value of a fact, or the default of a fact that the host gave no
// measure of.  The Option is a copy, so the read takes it whole.
template <class Fact>
[[nodiscard]] constexpr Fact fact_or_(::foundation::core::Option<Fact> fact, Fact fallback) noexcept {
    return static_cast<::foundation::core::Option<Fact>&&>(fact).value_or(fallback);
}

}  // namespace detail

// The measured facts of the host, each one or none (unknown facts).
struct WaitFacts final {
    ::foundation::core::Option<WaitNanoseconds> wake{};
    ::foundation::core::Option<WaitNanoseconds> pause{};
    ::foundation::core::Option<StealShare> steal{};
};

// The spin of a budget in nanoseconds (the rule): the wake cost, shortened by
// the steal share.  A steal share past the whole time counts as the whole.
// The product splits the wake cost into whole shares and a rest, so it does
// not overflow for each wake cost.
[[nodiscard]] constexpr WaitNanoseconds spin_nanoseconds_of(WaitFacts const& facts) noexcept {
    std::uint64_t const wake = detail::fact_or_(facts.wake, kDefaultWakeNanos).raw();
    std::uint64_t const share = detail::fact_or_(facts.steal, StealShare{std::uint32_t{0}}).raw();
    std::uint64_t const whole = kWholeShare.raw();
    std::uint64_t const kept = whole - (share < whole ? share : whole);
    return WaitNanoseconds{wake / whole * kept + wake % whole * kept / whole};
}

// The domain of the weight of a wake (wake weight).
struct WakeWeightDomain final {};

// The count of wake costs that a waiter spins when its waker pays the wake
// (wake weight).
using WakeWeight = ::foundation::core::CountOf<WakeWeightDomain, std::uint32_t>;

// The facts of a waiter whose waker pays the wake (wake weight): the wake
// cost, or its default, times weight.  A product past the largest value of
// WaitNanoseconds counts as that value.  The other facts stay.
[[nodiscard]] constexpr WaitFacts weighted_by(WaitFacts facts, WakeWeight weight) noexcept {
    std::uint64_t const wake = detail::fact_or_(facts.wake, kDefaultWakeNanos).raw();
    std::uint64_t weighted = 0;
    if (__builtin_mul_overflow(wake, std::uint64_t{weight.raw()}, &weighted)) weighted = ~std::uint64_t{0};
    facts.wake = ::foundation::core::Option<WaitNanoseconds>::some(WaitNanoseconds{weighted});
    return facts;
}

// The pauses between two reads of the counter (reads of the counter): one
// read in about each kTargetCheckNanos, clamped to the range.  A pause of no
// time counts as the default pause.
[[nodiscard]] constexpr SpinPauses check_pauses_of(WaitFacts const& facts) noexcept {
    std::uint64_t const measured = detail::fact_or_(facts.pause, kDefaultPauseNanos).raw();
    std::uint64_t const pause = measured == 0 ? kDefaultPauseNanos.raw() : measured;
    std::uint64_t const pauses = kTargetCheckNanos.raw() / pause;
    if (pauses < kLeastCheckPauses.raw()) return kLeastCheckPauses;
    if (pauses > kMostCheckPauses.raw()) return kMostCheckPauses;
    return SpinPauses{::foundation::core::saturating_narrow<std::uint32_t>(pauses)};
}

// The rate of the counter of the core (rate): ticks = (nanoseconds *
// multiplier) >> shift.  The rate of zero has the multiplier zero.
struct TickRate {
    std::uint32_t multiplier = 0;
    std::uint32_t shift = 0;

    [[nodiscard]] constexpr bool operator==(TickRate const& other) const noexcept = default;
};

namespace detail {

// The product of a count of ticks and a power of two of the shift.
__extension__ using WideTicks = unsigned __int128;

// The high half and the low half of a product.
[[nodiscard]] constexpr std::uint64_t high_of_(WideTicks product) noexcept {
    return static_cast<std::uint64_t>((product >> 64) & ~std::uint64_t{0});
}
[[nodiscard]] constexpr std::uint64_t low_of_(WideTicks product) noexcept {
    return static_cast<std::uint64_t>(product & ~std::uint64_t{0});
}

}  // namespace detail

// The rate of a counter that counted ticks in span.  The shift is the
// largest one, at most 63, that keeps the multiplier below 2^32, and the
// multiplier is rounded to the nearest integer.  Zero ticks, a span of zero,
// or a rate of 2^32 ticks or more in each nanosecond give the rate of zero.
// Each quotient is one divide_wide of foundation/core/Arithmetic.h.  A
// dividend whose high half is at or past the span has a quotient of 2^64 or
// more, past the limit, so the shift after it follows with no division.
// Complexity: at most 64 divisions.
[[nodiscard]] constexpr TickRate tick_rate_of(SpinCounterTicks ticks, WaitNanoseconds span) noexcept {
    std::uint64_t const count = ticks.raw();
    std::uint64_t const nanoseconds = span.raw();
    if (count == 0 || nanoseconds == 0) return TickRate{};
    constexpr std::uint64_t kMultiplierLimit = std::uint64_t{1} << 32;
    for (std::uint32_t shift = 63;; --shift) {
        detail::WideTicks const dividend =
            ::foundation::core::shift_left_wide(detail::WideTicks{count},
                                                ::foundation::core::wrapping_narrow<int>(shift))
            + nanoseconds / 2;
        std::uint64_t const high = detail::high_of_(dividend);
        if (high < nanoseconds) {
            std::uint64_t const multiplier =
                ::foundation::core::divide_wide(high, detail::low_of_(dividend), nanoseconds);
            if (multiplier < kMultiplierLimit) {
                return TickRate{.multiplier = static_cast<std::uint32_t>(multiplier & ~std::uint32_t{0}),
                                .shift = shift};
            }
        }
        if (shift == 0) return TickRate{};
    }
}

// The ticks of a time at rate.  A time of 2^32 nanoseconds or more, about
// 4.3 seconds, counts as 2^32 - 1 nanoseconds, so the product fits in 64
// bits.
[[nodiscard]] constexpr SpinCounterTicks ticks_of(TickRate rate, WaitNanoseconds time) noexcept {
    std::uint64_t const nanoseconds = time.raw() < (std::uint64_t{1} << 32) ? time.raw() : ~std::uint32_t{0};
    return SpinCounterTicks{(nanoseconds * rate.multiplier) >> rate.shift};
}

// The nanoseconds of ticks at rate, the inverse of ticks_of: ticks times
// 2^shift over the multiplier, or no value at the rate of zero.  The
// quotient is one divide_wide of foundation/core/Arithmetic.h.  A dividend
// whose high half is at or past the multiplier has a time past the largest
// value, and it counts as that value.  Complexity: one division.
[[nodiscard]] constexpr ::foundation::core::Option<WaitNanoseconds> nanoseconds_of(TickRate rate,
                                                                                   SpinCounterTicks ticks) noexcept {
    using Time = ::foundation::core::Option<WaitNanoseconds>;
    if (rate.multiplier == 0) return Time{};
    // A shift past 127 gives the dividend 0.  A shift of 127 or less keeps its
    // value in the int of the door.
    int const shift = rate.shift < 128U ? ::foundation::core::wrapping_narrow<int>(rate.shift) : 128;
    detail::WideTicks const dividend = ::foundation::core::shift_left_wide(detail::WideTicks{ticks.raw()}, shift);
    std::uint64_t const high = detail::high_of_(dividend);
    if (high >= rate.multiplier) return Time::some(WaitNanoseconds{~std::uint64_t{0}});
    return Time::some(
        WaitNanoseconds{::foundation::core::divide_wide(high, detail::low_of_(dividend), rate.multiplier)});
}

// The budget of one waiter (the rule): the ticks of its spin, the pauses
// between two reads of the counter, and the ticks of the gap of the sign, or
// zero for no sign.  It is fixed when the waiter is built, and a wait reads
// it one time.
class WaitBudget final {
public:
    // The budget of a waiter that knows no fact (unknown facts): no spin, the
    // least pauses between two reads, and no sign.
    [[nodiscard]] static constexpr WaitBudget zero() noexcept {
        return WaitBudget{SpinCounterTicks{std::uint64_t{0}}, kLeastCheckPauses, SpinCounterTicks{std::uint64_t{0}}};
    }

    // The budget of the three facts.  The pauses between two reads are
    // clamped to kLeastCheckPauses and kMostCheckPauses.
    [[nodiscard]] static constexpr WaitBudget of(SpinCounterTicks spin, SpinPauses check,
                                                 SpinCounterTicks gap) noexcept {
        SpinPauses const clamped = check.raw() < kLeastCheckPauses.raw() ? kLeastCheckPauses
                                 : check.raw() > kMostCheckPauses.raw()  ? kMostCheckPauses
                                                                         : check;
        return WaitBudget{spin, clamped, gap};
    }

    [[nodiscard]] constexpr SpinCounterTicks spin_ticks() const noexcept { return spin_ticks_; }
    [[nodiscard]] constexpr SpinPauses check_pauses() const noexcept { return check_pauses_; }
    [[nodiscard]] constexpr SpinCounterTicks gap_ticks() const noexcept { return gap_ticks_; }

    // True when the budget reads the sign of a lost core: its gap is above
    // zero.
    [[nodiscard]] constexpr bool has_sign() const noexcept { return gap_ticks_.raw() != 0; }

    [[nodiscard]] friend constexpr bool operator==(WaitBudget const& left, WaitBudget const& right) noexcept {
        return left.spin_ticks_.raw() == right.spin_ticks_.raw()
            && left.check_pauses_.raw() == right.check_pauses_.raw() && left.gap_ticks_.raw() == right.gap_ticks_.raw();
    }

private:
    constexpr WaitBudget(SpinCounterTicks spin, SpinPauses check, SpinCounterTicks gap) noexcept
        : spin_ticks_{spin}, check_pauses_{check}, gap_ticks_{gap} {}

    SpinCounterTicks spin_ticks_{std::uint64_t{0}};
    SpinPauses check_pauses_{kLeastCheckPauses};
    std::uint32_t check_pauses_padding_ = 0;
    SpinCounterTicks gap_ticks_{std::uint64_t{0}};
    // No byte route builds a budget, so each budget comes from zero() or
    // of(), and its pauses between two reads lie in their range.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

namespace detail {

// The budget of a spin of some nanoseconds at rate: the spin and the gap in ticks,
// and the pauses between two reads from the facts.  The rate of zero, before the
// start-up hook or after a failed calibration, gives no spin and no sign, so the
// waiter parks at once.
[[nodiscard]] constexpr WaitBudget budget_of_nanoseconds(WaitNanoseconds spin, WaitFacts const& facts,
                                                         TickRate rate) noexcept {
    return WaitBudget::of(ticks_of(rate, spin), check_pauses_of(facts), ticks_of(rate, kLostCoreNanos));
}

}  // namespace detail

// The budget of a waiter from the facts of the host at rate (the rule).
[[nodiscard]] constexpr WaitBudget wait_budget_of(WaitFacts const& facts, TickRate rate) noexcept {
    return detail::budget_of_nanoseconds(spin_nanoseconds_of(facts), facts, rate);
}

// The budget of a wait that states its time (stated time), at rate.  The facts
// give only the pauses between two reads.
[[nodiscard]] constexpr WaitBudget stated_budget_of(SpinTime time, WaitFacts const& facts, TickRate rate) noexcept {
    return detail::budget_of_nanoseconds(WaitNanoseconds{std::uint64_t{time.nanoseconds}}, facts, rate);
}

// A rate that its first writer fixes (facts of the process).  The cell holds
// the rate of zero until the first write of a rate that is not zero, and
// then that rate for its life.  It does not copy or move, because each
// writer and each reader names the one cell.
class RateCell final : ::foundation::Pinned<RateCell> {
public:
    constexpr RateCell() noexcept = default;

    // The rate of the cell, with acquire order, or the rate of zero before
    // the first write.
    [[nodiscard]] TickRate read() const noexcept { return word_.load_acquire(); }

    // Writes rate with a compare-and-swap from the rate of zero, and gives
    // the rate that the cell holds after: rate, or the rate of the writer
    // that came first.  A rate of zero writes nothing.
    [[nodiscard]] TickRate fix_first(TickRate rate) noexcept {
        if (rate.multiplier == 0) return read();
        return word_.cas_acq_rel(TickRate{}, rate)
            .match([rate](::foundation::core::Unit) noexcept { return rate; },
                   [](::foundation::core::CasRefusal<TickRate> refusal) noexcept { return refusal.observed; });
    }

    // The rate of the cell: the rate that it holds, or else the rate of
    // calibrate, which fix_first writes.  Calibrate runs only when the read
    // finds the rate of zero.  Two callers that both find it both run their
    // calibration, and both give the rate of the first write.  Complexity:
    // one read, and one call of calibrate and one compare-and-swap when the
    // cell holds no rate.  The cell calls calibrate through call_lent of
    // foundation/Linear.h, so calibrate holds no linear value by value.
    template <class Calibrate>
        requires std::is_nothrow_invocable_r_v<TickRate, Calibrate&>
    [[nodiscard]] TickRate settle(Calibrate&& calibrate) noexcept {
        TickRate const held = read();
        if (held.multiplier != 0) return held;
        return fix_first(::foundation::linear::call_lent(calibrate));
    }

private:
    ::foundation::core::Atomic<TickRate> word_{TickRate{}};
};

// The source of the wake cost of the process, by rank (facts of the
// process): a source of a higher rank replaces one of a lower rank.
enum class WakeSource : std::uint32_t {
    none = 0,
    probe = 1,
    profile = 2,
};

// The door of the writes of the facts of the process.  This layer names no
// type of fixy, so the class has no definition here.  Its one definition is
// in src/fixy/os/SpinBudget.cpp (facts of the process).
class WaitFactsDoor;

// The rate and the facts of the process (facts of the process).  The reads
// are open, and each write is private to the door.  The process holds one
// object, detail::process_wait_facts, and a local object takes no write.
// Zero is no fact in each word of a fact:
//   pause_    the pause in nanoseconds plus one
//   steal_    the steal share in thousandths plus one
//   wake_     the rank of the source of the wake cost in the high 32 bits,
//             and the nanoseconds, up to 2^32 - 1, in the low 32 bits
//   is_wake_probe_claimed_
//             true after the first claim of the probe of the wake cost
// The default spin is no fact of the host.  The program sets it, and the object
// holds it beside the facts, because each budget comes from here:
//   default_spin_
//             the nanoseconds plus one of the time that the program set, or zero
// The first mint of a conversation reads the CPU allowance, and a later change of the
// limit changes no fact (settle_cpu_allowance_ of fixy/os/SpinBudget.h):
//   allowance_
//             the CpuAllowance plus one
class ProcessWaitFacts final : ::foundation::Pinned<ProcessWaitFacts> {
public:
    constexpr ProcessWaitFacts() noexcept = default;

    // The rate, with acquire order, or the rate of zero before the first
    // write.
    [[nodiscard]] TickRate read_rate() const noexcept { return rate_.read(); }

    // The facts: each fact that a source wrote, or none.
    [[nodiscard]] WaitFacts read_facts() const noexcept;

    // The budget of the facts at the rate.  It comes from the facts and the
    // rate at each read, so it needs no word of its own.
    [[nodiscard]] WaitBudget read_budget() const noexcept;

    // The budget of a wait that states its time, at the rate (stated time).
    [[nodiscard]] WaitBudget read_stated_budget(SpinTime time) const noexcept;

    // The budget of a wait that states no time: the default spin of the process, at
    // the rate (default spin).
    [[nodiscard]] WaitBudget read_default_budget() const noexcept;

    // The budget of a wait that dozes, at the rate (default spin).
    [[nodiscard]] WaitBudget read_doze_budget() const noexcept;

    // True after the program set its default spin (default spin).
    [[nodiscard]] bool has_set_default_spin() const noexcept { return default_spin_.load_acquire() != 0; }

    // The CPU allowance, or no value before the first write.
    [[nodiscard]] ::foundation::core::Option<CpuAllowance> read_allowance() const noexcept;

private:
    friend class WaitFactsDoor;

    // Writes the pause, or the steal share, when the object holds none.
    // True when the write took.  A value of 2^32 - 1 or more counts as
    // 2^32 - 2.
    [[nodiscard]] bool fix_pause_(WaitNanoseconds pause) noexcept;
    [[nodiscard]] bool fix_steal_(StealShare steal) noexcept;

    // Writes the wake cost from source.  True when the write took: no
    // source of the same or a higher rank wrote first.
    [[nodiscard]] bool fix_wake_(WakeSource source, WaitNanoseconds wake) noexcept;

    // True for the one caller that may probe the wake cost: the first
    // caller, while no source wrote the wake cost.
    [[nodiscard]] bool claim_wake_probe_() noexcept;

    // Writes the default spin.  True for the first call of the process, and a later
    // call writes nothing.
    [[nodiscard]] bool fix_default_spin_(SpinTime time) noexcept;

    // Writes the CPU allowance when the object holds none.  True when the write took.
    [[nodiscard]] bool fix_allowance_(CpuAllowance allowance) noexcept;

    // The budget of the time that the program set, or of the preset when it set none.
    [[nodiscard]] WaitBudget read_budget_or_(SpinTime preset) const noexcept;

    RateCell rate_{};
    ::foundation::core::Atomic<std::uint32_t> pause_{0};
    ::foundation::core::Atomic<std::uint32_t> steal_{0};
    ::foundation::core::Atomic<std::uint64_t> wake_{0};
    ::foundation::core::Atomic<bool> is_wake_probe_claimed_{false};
    ::foundation::core::Atomic<std::uint32_t> default_spin_{0};
    ::foundation::core::Atomic<std::uint32_t> allowance_{0};
};

namespace detail {

// The facts of the process.  It is one object for the process
// (CRUCIBLE_PROCESS_WIDE), also when two shared libraries include this
// header.  A wait of the base that holds no tag of Nondet reads it here, and
// it gives the budget only to the engine of foundation/os/WaitEngine.h.
CRUCIBLE_PROCESS_WIDE inline constinit ProcessWaitFacts process_wait_facts{};

}  // namespace detail

// The rate of the process (facts of the process).  The rate is a fact of
// the host, so the read takes the bare tag of Nondet.
[[nodiscard]] inline TickRate tick_rate_of_process(::foundation::core::Nondet /*nondet*/) noexcept {
    return detail::process_wait_facts.read_rate();
}

// The wait facts of the process (facts of the process): each fact that a
// source measured, or none.  The facts are facts of the host, so the read
// takes the bare tag of Nondet.
[[nodiscard]] inline WaitFacts wait_facts_of_process(::foundation::core::Nondet /*nondet*/) noexcept {
    return detail::process_wait_facts.read_facts();
}

// The wait budget of the process: the wait facts of the process at the rate
// of the process.  Before the start-up hook, and after a failed
// calibration, the rate is zero and the budget has no spin and no sign, so a
// wait then parks at once by design.  The budget is a fact of the host, so
// the read takes the bare tag of Nondet.
[[nodiscard]] inline WaitBudget wait_budget_of_process(::foundation::core::Nondet /*nondet*/) noexcept {
    return detail::process_wait_facts.read_budget();
}

// The budget of a wait that states its time, at the rate of the process
// (stated time).  The ticks of the time are a fact of the host, so the read
// takes the bare tag of Nondet.
[[nodiscard]] inline WaitBudget stated_budget_of_process(::foundation::core::Nondet /*nondet*/,
                                                         SpinTime time) noexcept {
    return detail::process_wait_facts.read_stated_budget(time);
}

// The budget of a wait that states no time, at the rate of the process (default
// spin).  The read takes the bare tag of Nondet, as above.
[[nodiscard]] inline WaitBudget default_budget_of_process(::foundation::core::Nondet /*nondet*/) noexcept {
    return detail::process_wait_facts.read_default_budget();
}

// The budget of a wait that dozes, at the rate of the process (default spin).  The read
// takes the bare tag of Nondet, as above.
[[nodiscard]] inline WaitBudget doze_budget_of_process(::foundation::core::Nondet /*nondet*/) noexcept {
    return detail::process_wait_facts.read_doze_budget();
}

// The CPU allowance of the process, or no value before the first conversation (facts of the
// process).  It is a fact of the host, so the read takes the bare tag of Nondet.
[[nodiscard]] inline ::foundation::core::Option<CpuAllowance>
cpu_allowance_of_process(::foundation::core::Nondet /*nondet*/) noexcept {
    return detail::process_wait_facts.read_allowance();
}

}  // namespace foundation::os
