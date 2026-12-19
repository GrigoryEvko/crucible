// The wait facts of the process of fixy/os/SpinBudget.h, and the two sources
// of its wake cost: the probe of fixy/os/WakeProbe.h and the profile door of
// fixy/os/SpinBudget.h.
//
// The inverse of the rate turns ticks back into nanoseconds.  The start-up hook
// measured the pause and read the steal of the host.  The first probe writes
// a wake cost and the spin of the budget of the process from it, and a second
// probe writes nothing.  The measured futex wake of a host profile replaces
// the wake of the probe, and a second profile write does not.  The budget of
// the process then spins the wake cost of the profile.

#include <fixy/os/WakeProbe.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/SpinBudget.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WaitBudget.h>

#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace os = ::foundation::os;
namespace spin = ::fixy::time;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The inverse of the rate: 2400 ticks at 2.4 GHz are 1000 ns, and the rate
// of zero gives none.
constexpr spin::TickRate kRate24 = spin::tick_rate_of(spin::CounterTicks{2400000000U}, spin::SpanNanos{1000000000U});
static_assert(
    spin::nanoseconds_of(kRate24, spin::CounterTicks{2400}).is_some_and([](os::WaitNanoseconds time) noexcept {
        return time.raw() >= 999 && time.raw() <= 1000;
    }));
static_assert(spin::nanoseconds_of(spin::TickRate{}, spin::CounterTicks{2400}).is_none());

// The median of the trips is the middle value of the sorted trips.
static_assert([] consteval {
    ::foundation::core::FixedArray<std::uint64_t, spin::kWakeProbeRounds> trips{};
    for (std::uint32_t round = 0; round < spin::kWakeProbeRounds; ++round) {
        trips.set(::foundation::core::Index<spin::kWakeProbeRounds>::check(round).expect("a round"),
                  std::uint64_t{(round * 7) % spin::kWakeProbeRounds} * 10);
    }
    return spin::median_of_trips(trips) == (spin::kWakeProbeRounds / 2) * 10;
}());

[[nodiscard]] eff::cap::Nondet nondet() noexcept { return eff::extract_bare_from_ctx<eff::Effect::Nondet>(kTest); }

// The hook measured the pause of the plain arm and the steal of the host, and
// no source wrote a wake cost.
void test_the_hook_measured_the_pause_and_the_steal() {
    os::WaitFacts const facts = spin::wait_facts_of_process(nondet());
    CRUCIBLE_TEST_ASSERT(kTest, facts.pause.is_some() && facts.steal.is_some() && facts.wake.is_none());
    CRUCIBLE_TEST_ASSERT(kTest, spin::wait_budget_of_process(nondet())
                                    == spin::wait_budget_of(facts, spin::tick_rate_of_process(nondet())));
    ::fixy::check::pass(kTest, "  the hook measured the pause and the steal\n");
}

// The first probe writes the wake cost, and the budget of the process takes
// it.  A second probe writes nothing.
void test_one_probe_writes_the_wake_cost(::fixy::BgLoadCtx const& bg) {
    spin::probe_wake_cost_once(bg);
    os::WaitFacts const probed = spin::wait_facts_of_process(nondet());
    CRUCIBLE_TEST_ASSERT(kTest, probed.wake.is_some_and([](os::WaitNanoseconds wake) noexcept {
        return wake.raw() > 0 && wake.raw() < 100000000U;
    }));
    CRUCIBLE_TEST_ASSERT(kTest, spin::wait_budget_of_process(nondet())
                                    == spin::wait_budget_of(probed, spin::tick_rate_of_process(nondet())));
    spin::probe_wake_cost_once(bg);
    CRUCIBLE_TEST_ASSERT(kTest, spin::wait_facts_of_process(nondet()).wake == probed.wake);
    ::fixy::check::pass(kTest, "  one probe writes the wake cost\n");
}

// The measured futex wake of a host profile replaces the wake of the probe,
// and the budget of the process spins it.  A second profile write cannot
// replace the first, because its source has the same rank.
void test_a_profile_replaces_the_probe() {
    CRUCIBLE_TEST_ASSERT(kTest, spin::fix_wake_cost_from_profile(os::WaitNanoseconds{std::uint64_t{4200}}));
    os::WaitFacts const facts = spin::wait_facts_of_process(nondet());
    CRUCIBLE_TEST_ASSERT(kTest,
                         facts.wake.is_some_and([](os::WaitNanoseconds wake) noexcept { return wake.raw() == 4200; }));
    CRUCIBLE_TEST_ASSERT(kTest, spin::wait_budget_of_process(nondet())
                                    == spin::wait_budget_of(facts, spin::tick_rate_of_process(nondet())));
    CRUCIBLE_TEST_ASSERT(kTest, !spin::fix_wake_cost_from_profile(os::WaitNanoseconds{std::uint64_t{9000}}));
    CRUCIBLE_TEST_ASSERT(kTest, spin::wait_facts_of_process(nondet()).wake.is_some_and(
                                    [](os::WaitNanoseconds wake) noexcept { return wake.raw() == 4200; }));
    ::fixy::check::pass(kTest, "  a profile replaces the wake cost of the probe\n");
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    test_the_hook_measured_the_pause_and_the_steal();
    test_one_probe_writes_the_wake_cost(bg);
    test_a_profile_replaces_the_probe();
    ::fixy::check::pass(kTest, "test_os_wake_probe: all PASSED\n");
    return 0;
}
