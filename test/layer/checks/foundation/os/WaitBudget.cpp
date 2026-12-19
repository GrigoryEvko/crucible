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
    std::uint64_t const gap = gap_nanoseconds_of(facts_of_pause(pause)).raw();
    return pauses >= kLeastCheckPauses.raw() && pauses <= kMostCheckPauses.raw() && gap >= kLeastGapNanos.raw();
};
constexpr auto each_pause_cost = core::for_each_value<std::uint8_t, stays_in_the_range>();
static_assert(each_pause_cost.holds(), each_pause_cost.report());

// The gap of the sign is kGapRounds rounds of a check, and at least the
// least gap: a pause of 100 ns gives 10 pauses, so 16 rounds of 1 us fall
// below the least gap.
static_assert(gap_nanoseconds_of(facts_of_pause(100)).raw() == kLeastGapNanos.raw());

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

}  // namespace foundation::os::detail::wait_budget_checks
