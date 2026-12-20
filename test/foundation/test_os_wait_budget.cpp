// The rate cell and the facts of the process of foundation/os/WaitBudget.h.
//
//   - A new cell reads the rate of zero, and the wait budget at that rate has
//     no spin and no sign, so a wait before the start-up hook parks at once.
//   - The first write of a rate fixes it: a later write and a write of the
//     rate of zero keep it.
//   - A settle of a cell that holds a rate gives that rate, and its
//     calibration does not run.
//   - A settle whose calibration loses the swap to a write in the middle gives
//     the rate of that write.
//   - Two hooks race a settle of one cell with two calibrations, for many
//     rounds on new cells.  Both end with the one rate of the cell, which is
//     the rate of one of them, and a later settle gives it with no
//     calibration.
//   - The process holds a rate.  The test names no symbol of the file of the
//     start-up hook, and each link of fixy takes that file, so the hook ran.

#include <foundation/os/WaitBudget.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

inline constexpr os::WaitNanoseconds kOneSecond{std::uint64_t{1000000000}};

// The rates of the calibrations of two hooks: 1 GHz and 2.4 GHz.
inline constexpr os::TickRate kRateOfFirstHook =
    os::tick_rate_of(os::SpinCounterTicks{std::uint64_t{1000000000}}, kOneSecond);
inline constexpr os::TickRate kRateOfSecondHook =
    os::tick_rate_of(os::SpinCounterTicks{std::uint64_t{2400000000}}, kOneSecond);

// The rounds of the race, each on a new cell.
inline constexpr std::uint32_t kRaceRounds = 128;

void a_new_cell_holds_no_rate(TestRunnerCtx const& test) {
    os::RateCell const cell{};
    CRUCIBLE_TEST_ASSERT(test, cell.read() == os::TickRate{});
    os::WaitBudget const budget = os::wait_budget_of(os::WaitFacts{}, cell.read());
    CRUCIBLE_TEST_ASSERT(test, budget.spin_ticks().raw() == 0 && !budget.has_sign());
    pass(test, "  a_new_cell_holds_no_rate: PASSED\n");
}

void the_first_write_fixes_the_rate(TestRunnerCtx const& test) {
    os::RateCell cell{};
    CRUCIBLE_TEST_ASSERT(test, cell.fix_first(os::TickRate{}) == os::TickRate{});
    CRUCIBLE_TEST_ASSERT(test, cell.read() == os::TickRate{});
    CRUCIBLE_TEST_ASSERT(test, cell.fix_first(kRateOfFirstHook) == kRateOfFirstHook);
    CRUCIBLE_TEST_ASSERT(test, cell.fix_first(kRateOfSecondHook) == kRateOfFirstHook);
    CRUCIBLE_TEST_ASSERT(test, cell.fix_first(os::TickRate{}) == kRateOfFirstHook);
    CRUCIBLE_TEST_ASSERT(test, cell.read() == kRateOfFirstHook);
    pass(test, "  the_first_write_fixes_the_rate: PASSED\n");
}

void a_held_rate_skips_the_calibration(TestRunnerCtx const& test) {
    os::RateCell cell{};
    static_cast<void>(cell.fix_first(kRateOfFirstHook));
    core::Tally calibrations{};
    os::TickRate const settled = cell.settle([&calibrations]() noexcept {
        calibrations.add(1);
        return kRateOfSecondHook;
    });
    CRUCIBLE_TEST_ASSERT(test, settled == kRateOfFirstHook && calibrations.read() == 0);
    pass(test, "  a_held_rate_skips_the_calibration: PASSED\n");
}

// The calibration of the settle runs after its read found no rate.  A write
// of the other rate in the middle wins the swap, and the settle gives it.
void a_lost_swap_takes_the_rate_of_the_winner(TestRunnerCtx const& test) {
    os::RateCell cell{};
    os::TickRate const settled = cell.settle([&cell]() noexcept {
        static_cast<void>(cell.fix_first(kRateOfFirstHook));
        return kRateOfSecondHook;
    });
    CRUCIBLE_TEST_ASSERT(test, settled == kRateOfFirstHook && cell.read() == kRateOfFirstHook);
    pass(test, "  a_lost_swap_takes_the_rate_of_the_winner: PASSED\n");
}

// One hook of a round: it counts its arrival, waits for the other hook, and
// settles the cell with a calibration of rate that counts its call.
[[nodiscard]] os::TickRate settle_as_a_hook(os::RateCell& cell, core::Atomic<std::uint32_t>& arrivals,
                                            core::Tally& calibrations, os::TickRate rate) noexcept {
    static_cast<void>(arrivals.fetch_add_acq_rel(1));
    while (arrivals.load_acquire() < 2) {
        CRUCIBLE_SPIN_PAUSE;
    }
    return cell.settle([&calibrations, rate]() noexcept {
        calibrations.add(1);
        return rate;
    });
}

void two_hooks_end_with_one_rate(TestRunnerCtx const& test) {
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    for (std::uint32_t round = 0; round < kRaceRounds; ++round) {
        os::RateCell cell{};
        core::Atomic<std::uint32_t> arrivals{0};
        core::Tally calibrations{};
        core::Atomic<os::TickRate> first{os::TickRate{}};
        core::Atomic<os::TickRate> second{os::TickRate{}};
        ::fixy::thread::run_joined_raw_probe(
            bg, test, "two hooks race a settle of one rate cell on purpose", ::fixy::thread::ThreadOptions{},
            [&cell, &arrivals, &calibrations, &first] noexcept {
                first.store_release(settle_as_a_hook(cell, arrivals, calibrations, kRateOfFirstHook));
            },
            [&cell, &arrivals, &calibrations, &second] noexcept {
                second.store_release(settle_as_a_hook(cell, arrivals, calibrations, kRateOfSecondHook));
            })
            .expect("the host starts the two hooks");
        os::TickRate const held = cell.read();
        CRUCIBLE_TEST_ASSERT(test, first.load_acquire() == held && second.load_acquire() == held);
        CRUCIBLE_TEST_ASSERT(test, held == kRateOfFirstHook || held == kRateOfSecondHook);
        CRUCIBLE_TEST_ASSERT(test, calibrations.read() >= 1 && calibrations.read() <= 2);
        core::Tally later_calibrations{};
        os::TickRate const later = cell.settle([&later_calibrations]() noexcept {
            later_calibrations.add(1);
            return kRateOfFirstHook;
        });
        CRUCIBLE_TEST_ASSERT(test, later == held && later_calibrations.read() == 0);
    }
    pass(test, "  two_hooks_end_with_one_rate: PASSED\n");
}

// The start-up hook of src/fixy/os/SpinBudget.cpp gave the process a rate
// between 1 MHz and 10 GHz, and the budget of the process is the budget of
// its facts at that rate.
void the_process_holds_a_rate(TestRunnerCtx const& test) {
    core::Nondet const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(test);
    std::uint64_t const ticks_of_a_second = os::ticks_of(os::tick_rate_of_process(nondet), kOneSecond).raw();
    CRUCIBLE_TEST_ASSERT(test, ticks_of_a_second >= 1000000U && ticks_of_a_second <= 10000000000U);
    CRUCIBLE_TEST_ASSERT(
        test, os::wait_budget_of_process(nondet)
                  == os::wait_budget_of(os::wait_facts_of_process(nondet), os::tick_rate_of_process(nondet)));
    pass(test, "  the_process_holds_a_rate: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{eff::testing::test()};
    a_new_cell_holds_no_rate(test);
    the_first_write_fixes_the_rate(test);
    a_held_rate_skips_the_calibration(test);
    a_lost_swap_takes_the_rate_of_the_winner(test);
    two_hooks_end_with_one_rate(test);
    the_process_holds_a_rate(test);
    pass(test, "test_os_wait_budget: PASSED\n");
    return 0;
}
