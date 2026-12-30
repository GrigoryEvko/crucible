// The compile-time checks of foundation/os/WaitBudget.h.

#include <foundation/os/WaitBudget.h>

#include <foundation/core/Choice.h>
#include <foundation/core/Domain.h>

#include <cstdint>
#include <type_traits>

namespace foundation::os::detail::wait_budget_checks {

namespace core = ::foundation::core;

[[nodiscard]] constexpr WaitFacts facts_of_pause(std::uint64_t pause) noexcept {
    return WaitFacts{core::none, core::Option<WaitNanoseconds>::some(WaitNanoseconds{pause}), core::none};
}

// A host that measured nothing spins for the default wake cost, and never
// longer (unknown facts).  A steal share shortens the spin, and the whole
// share or more gives no spin.
static_assert(spin_nanoseconds_of(WaitFacts{}).raw() == kDefaultWakeNanos.raw());
static_assert(spin_nanoseconds_of(WaitFacts{core::Option<WaitNanoseconds>::some(WaitNanoseconds{std::uint64_t{2000}}),
                                            core::none, core::Option<StealShare>::some(StealShare{std::uint32_t{250}})})
                  .raw()
              == 1500);
static_assert(spin_nanoseconds_of(WaitFacts{core::none, core::none,
                                            core::Option<StealShare>::some(StealShare{std::uint32_t{1700}})})
                  .raw()
              == 0);

// The weight of a wake multiplies the wake cost, or its default, and keeps
// the other facts.  A product past the largest value saturates, and the spin
// of that wake cost with a steal share does not overflow: it keeps 3/4 of
// the whole shares of the wake cost.
static_assert(spin_nanoseconds_of(weighted_by(WaitFacts{}, WakeWeight{std::uint32_t{32}})).raw()
              == 32 * kDefaultWakeNanos.raw());
static_assert(check_pauses_of(weighted_by(facts_of_pause(33), WakeWeight{std::uint32_t{32}})).raw() == 30);
inline constexpr std::uint64_t kLargestNanos = ~std::uint64_t{0};
inline constexpr WaitFacts kSaturated{core::Option<WaitNanoseconds>::some(WaitNanoseconds{kLargestNanos / 2}),
                                      core::none, core::Option<StealShare>::some(StealShare{std::uint32_t{250}})};
static_assert(weighted_by(kSaturated, WakeWeight{std::uint32_t{4}}).wake.value_or(WaitNanoseconds{0}).raw()
              == kLargestNanos);
static_assert(spin_nanoseconds_of(weighted_by(kSaturated, WakeWeight{std::uint32_t{4}})).raw()
              == kLargestNanos / 1000 * 750 + kLargestNanos % 1000 * 750 / 1000);

// The pauses between two reads aim at one read in each microsecond, and the
// clamp holds them in the range at each pause cost of 0 to 255 ns, at the
// two edges and between them.
static_assert(check_pauses_of(facts_of_pause(33)).raw() == 30);
static_assert(check_pauses_of(facts_of_pause(1)).raw() == kMostCheckPauses.raw());
static_assert(check_pauses_of(facts_of_pause(200)).raw() == kLeastCheckPauses.raw());
static_assert(check_pauses_of(WaitFacts{}).raw() == kTargetCheckNanos.raw() / kDefaultPauseNanos.raw());
inline constexpr auto stays_in_the_range = [](std::uint8_t pause) noexcept {
    std::uint32_t const pauses = check_pauses_of(facts_of_pause(pause)).raw();
    return pauses >= kLeastCheckPauses.raw() && pauses <= kMostCheckPauses.raw();
};
constexpr auto each_pause_cost = core::for_each_value<std::uint8_t, stays_in_the_range>();
static_assert(each_pause_cost.holds(), each_pause_cost.report());

// Each unit of a stated time gives its nanoseconds, the longest time is 10
// milliseconds, and the time of a default is zero (stated time).
static_assert((1500_ns).nanoseconds == 1500);
static_assert(10_us == 10000_ns);
static_assert(10_ms == 10000_us && 10_ms == 10000000_ns);
static_assert(kLongestSpin.nanoseconds == SpinTime::kMostNanoseconds);
static_assert(SpinTime{} == 0_ms && SpinTime{}.nanoseconds == 0);
static_assert(kShortSpin.nanoseconds == 10000);

// A bare number is no time, as a value and as a template argument.
static_assert(!std::is_constructible_v<SpinTime, std::uint32_t> && !std::is_convertible_v<int, SpinTime>);

// The zero budget spins no tick and reads no sign, and of() clamps the
// pauses of a check.
static_assert(WaitBudget::zero().spin_ticks().raw() == 0 && !WaitBudget::zero().has_sign());
static_assert(WaitBudget::of(SpinCounterTicks{std::uint64_t{9000}}, SpinPauses{std::uint32_t{1}},
                             SpinCounterTicks{std::uint64_t{60000}})
                  .check_pauses()
                  .raw()
              == kLeastCheckPauses.raw());
static_assert(WaitBudget::of(SpinCounterTicks{std::uint64_t{9000}}, SpinPauses{std::uint32_t{1u << 20}},
                             SpinCounterTicks{std::uint64_t{60000}})
                  .has_sign());
// No byte route builds a budget: the seal takes it out of trivially
// copyable, and the copy keeps the three facts.
static_assert(!std::is_default_constructible_v<WaitBudget> && !std::is_trivially_copyable_v<WaitBudget>);
static_assert(std::is_nothrow_copy_constructible_v<WaitBudget> && std::is_nothrow_copy_assignable_v<WaitBudget>);
static_assert(sizeof(WaitBudget) == 24);

// The halves of a product split it with no loss.
inline constexpr detail::WideTicks kWideProduct =
    (detail::WideTicks{0x7FFFFFFFFFFFFFFFULL} << 64) | 0x123456789ABCDEFULL;
static_assert(detail::high_of_(kWideProduct) == 0x7FFFFFFFFFFFFFFFULL);
static_assert(detail::low_of_(kWideProduct) == 0x123456789ABCDEFULL);

// The rate of a counter of 1 GHz, 2.4 GHz and 25 MHz, with the largest shift
// that keeps the multiplier below 2^32, and the ticks of a time at each rate
// (rate).
inline constexpr WaitNanoseconds kOneSecond{std::uint64_t{1000000000}};
inline constexpr TickRate kOneGhz = tick_rate_of(SpinCounterTicks{std::uint64_t{1000000000}}, kOneSecond);
static_assert(kOneGhz == TickRate{.multiplier = std::uint32_t{1} << 31, .shift = 31});
static_assert(ticks_of(kOneGhz, WaitNanoseconds{std::uint64_t{1000}}).raw() == 1000);
inline constexpr TickRate kTsc = tick_rate_of(SpinCounterTicks{std::uint64_t{2400000000}}, kOneSecond);
static_assert(kTsc == TickRate{.multiplier = 2576980378U, .shift = 30});
static_assert(ticks_of(kTsc, WaitNanoseconds{std::uint64_t{1000000}}).raw() == 2400000);
inline constexpr TickRate kGenericTimer = tick_rate_of(SpinCounterTicks{std::uint64_t{25000000}}, kOneSecond);
static_assert(kGenericTimer == TickRate{.multiplier = 3435973837U, .shift = 37});
static_assert(ticks_of(kGenericTimer, WaitNanoseconds{std::uint64_t{1000000}}).raw() == 25000);

// A counter of 5 GHz converts 2^32 - 1 ns with no overflow, and a time of
// 2^32 ns or more counts as 2^32 - 1 ns.
inline constexpr WaitNanoseconds kLargestTime{std::uint64_t{~std::uint32_t{0}}};
inline constexpr TickRate kFast = tick_rate_of(SpinCounterTicks{std::uint64_t{5000000000}}, kOneSecond);
static_assert(kFast.shift == 29);
static_assert(ticks_of(kFast, kLargestTime).raw() == 21474836475U);
static_assert(ticks_of(kOneGhz, WaitNanoseconds{~std::uint64_t{0}}) == ticks_of(kOneGhz, kLargestTime));

// Zero ticks, a span of zero, and a rate of 2^32 ticks or more in each
// nanosecond give the rate of zero, and the rate of zero gives zero ticks.
static_assert(tick_rate_of(SpinCounterTicks{std::uint64_t{0}}, kOneSecond) == TickRate{});
static_assert(tick_rate_of(SpinCounterTicks{std::uint64_t{1000000000}}, WaitNanoseconds{std::uint64_t{0}})
              == TickRate{});
static_assert(tick_rate_of(SpinCounterTicks{~std::uint64_t{0}}, WaitNanoseconds{std::uint64_t{1}}) == TickRate{});
static_assert(ticks_of(TickRate{}, kLargestTime).raw() == 0);

// The inverse of the rate: 2400 ticks at 2.4 GHz are 1000 ns, and the rate
// of zero gives none.
static_assert(nanoseconds_of(kTsc, SpinCounterTicks{std::uint64_t{2400}})
                  .is_some_and([](WaitNanoseconds time) noexcept { return time.raw() >= 999 && time.raw() <= 1000; }));
static_assert(nanoseconds_of(TickRate{}, SpinCounterTicks{std::uint64_t{2400}}).is_none());

// The wait budget of a host that measured nothing, at 1 GHz: the default
// wake cost of 3 us in ticks, 25 pauses of 40 ns between two reads, and the
// gap of 250 us.  The rate of zero gives no spin and no sign, so the
// waiter parks at once.
inline constexpr WaitBudget kMeasuredNothing = wait_budget_of(WaitFacts{}, kOneGhz);
static_assert(kMeasuredNothing.spin_ticks().raw() == kDefaultWakeNanos.raw());
static_assert(kMeasuredNothing.check_pauses().raw() == 25);
static_assert(kMeasuredNothing.gap_ticks().raw() == 250000 && kMeasuredNothing.has_sign());
inline constexpr WaitBudget kBeforeTheHook = wait_budget_of(WaitFacts{}, TickRate{});
static_assert(kBeforeTheHook.spin_ticks().raw() == 0 && !kBeforeTheHook.has_sign());

// The budget of a stated time spins that time, whatever the wake cost and the
// steal share of the host are.  Its check comes from the pause, and its gap is
// that of each budget.  A time of zero gives no spin, and so does the rate of
// zero (stated time).
inline constexpr WaitFacts kSlowWakesAndSteal{
    core::Option<WaitNanoseconds>::some(WaitNanoseconds{std::uint64_t{70000}}),
    core::Option<WaitNanoseconds>::some(WaitNanoseconds{std::uint64_t{100}}),
    core::Option<StealShare>::some(StealShare{std::uint32_t{900}})};
inline constexpr WaitBudget kStated = stated_budget_of(2_ms, kSlowWakesAndSteal, kOneGhz);
static_assert(kStated.spin_ticks().raw() == 2000000 && kStated.check_pauses().raw() == 10);
static_assert(kStated.gap_ticks().raw() == 250000);
static_assert(stated_budget_of(2_ms, WaitFacts{}, kOneGhz).spin_ticks().raw() == 2000000);
static_assert(stated_budget_of(0_ms, kSlowWakesAndSteal, kOneGhz).spin_ticks().raw() == 0);
inline constexpr WaitBudget kStatedBeforeTheHook = stated_budget_of(kShortSpin, WaitFacts{}, TickRate{});
static_assert(kStatedBeforeTheHook.spin_ticks().raw() == 0 && !kStatedBeforeTheHook.has_sign());

// A doze of a process with a CPU limit spins for less, about the cost of one park and its
// wake.
static_assert(doze_spin_of(CpuAllowance::each_cpu) == kDozeSpin && kDozeSpin == 50_us);
static_assert(doze_spin_of(CpuAllowance::limited) == kDefaultSpin && kDefaultSpin == 10_us);

// A rate is one word with no padding, so its cell compares and swaps it
// whole.  The rate cell and the facts of the process do not copy or move,
// because each reader and each writer names the one object.
static_assert(sizeof(TickRate) == 8 && std::has_unique_object_representations_v<TickRate>);
static_assert(sizeof(RateCell) == 8);
static_assert(!std::is_copy_constructible_v<RateCell> && !std::is_move_constructible_v<RateCell>);
static_assert(!std::is_copy_constructible_v<ProcessWaitFacts> && !std::is_move_constructible_v<ProcessWaitFacts>);

}  // namespace foundation::os::detail::wait_budget_checks
