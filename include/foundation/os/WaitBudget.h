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
//   spin_nanoseconds_of(facts), check_pauses_of(facts), gap_nanoseconds_of(facts)
//                          the three facts of a budget in nanoseconds and
//                          pauses, before the conversion to ticks
//   WakeWeight             the count of wake costs that a waiter spins when
//                          its waker pays the wake
//   weighted_by(facts, weight)
//                          the facts of such a waiter: the wake cost times
//                          the weight
//
// Rule
//   A wait spins while it has cost less than one park and its wake, and then
//   it parks: the bound of two of the ski-rental problem.  So the spin of a
//   budget is the cost of a park and a wake, and a high steal share shortens
//   it: spin = wake * (1000 - steal) / 1000, with the steal in thousandths.
//   A wait in a context with no park, such as the spin of a lock of a Div
//   context, reads no budget: it backs off with back_off_until of
//   foundation/os/WaitEngine.h.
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
//   A spin reads the counter once each check_pauses pauses.  The pauses aim
//   at one read in each microsecond, kTargetCheckNanos / pause, clamped to
//   kLeastCheckPauses and kMostCheckPauses, so the end test has the same
//   grain on a host with a fast pause and on a host with a slow one.
//
// Sign of a lost core
//   Two reads of the counter more than the gap apart mean that the waiter
//   did not run between them: the host or the scheduler took its core.  The
//   spin of the engine then ends at once, and the wait parks.  The gap is the
//   time of kGapRounds rounds of pauses, and at least kLeastGapNanos, so a
//   slow round is no sign.
//
// Unknown facts
//   A fact that the host gives no measure of takes its default: the wake
//   cost kDefaultWakeNanos and the pause cost kDefaultPauseNanos, and no
//   steal.  So a spin never passes the default wake cost on a host that
//   measured nothing.  A budget in ticks needs the rate of the counter, which
//   only the start-up hook knows, so a budget made before the hook is
//   WaitBudget::zero(), and its wait parks at once by design.  The
//   conversion to ticks is in fixy/os/SpinBudget.h, beside the rate.
//
// A budget changes only the time of a wait, and each wait ends at the same
// event with the same value, so no result depends on a budget.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/ByteSeal.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Quantity.h>

#include <cstdint>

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

// The rounds of pauses in the gap of the sign, and the least gap (sign of a
// lost core).
inline constexpr std::uint64_t kGapRounds = 16;
inline constexpr WaitNanoseconds kLeastGapNanos{std::uint64_t{20000}};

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

// The gap of the sign in nanoseconds (sign of a lost core): kGapRounds rounds
// of the pauses of a check, and at least kLeastGapNanos.
[[nodiscard]] constexpr WaitNanoseconds gap_nanoseconds_of(WaitFacts const& facts) noexcept {
    std::uint64_t const measured = detail::fact_or_(facts.pause, kDefaultPauseNanos).raw();
    std::uint64_t const pause = measured == 0 ? kDefaultPauseNanos.raw() : measured;
    std::uint64_t const rounds = kGapRounds * check_pauses_of(facts).raw() * pause;
    return WaitNanoseconds{rounds < kLeastGapNanos.raw() ? kLeastGapNanos.raw() : rounds};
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

}  // namespace foundation::os
