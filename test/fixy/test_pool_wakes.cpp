// Tests of the futex wakes of a large host with little work (the end of a
// search of fixy/concurrent/SleepRoster.h, on the pool of
// fixy/concurrent/WorkerPool.h).
//
// The host has 64 seats, and a pause before each round lets them sleep.  The
// first test gives two callers one searcher for their two jobs, so the job that
// the searcher leaves needs a wake of a second seat.  The second test counts the
// wakes of runs that need one helper.  A third test looks for the wake cost of the
// process at the start of a host, a fourth one for the count of the seats past which no
// seat spins before its park, and a fifth one for the hosts whose seats do not stay
// after their part of a call.  Each wait has a failure bound with the name of the
// wait (test/bounded_wait.h).

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/Sched.h>
#include <fixy/os/SpinBudget.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/WaitBudget.h>

#include "../bounded_wait.h"
#include "../door_keys.h"

#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
using ::bounded_wait::wait_for;
using ::foundation::core::Atomic;
using ::foundation::core::GrainId;

constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};
// The bare tag of Nondet of a read of the count of the wakes.
constexpr eff::cap::Nondet kSnapshot = eff::testing::test().nondet;

// A context that mints a host.
using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// A context that runs on a host.
using RunCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;

constexpr std::size_t kSeats = 64;
constexpr std::size_t kSlots = 2;
using Host = cc::PoolHost<kSeats, kSlots>;
using Worker = cc::PoolWorker<kSeats, kSlots>;

// The Box of a host of seats seats of a flat plan, and of a host of 64 seats.
[[nodiscard]] ::fixy::Box<Host> mint_host_of(cc::WorkerCount seats) noexcept {
    return cc::mint_pool_host<kSeats, kSlots>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                              cc::WorkerPlan<kSeats>::flat(seats))
        .expect("the test starts each seat of the host");
}
[[nodiscard]] ::fixy::Box<Host> mint_host() noexcept { return mint_host_of(cc::WorkerCount{kSeats}); }

// Lets each seat of the host sleep.  The pauses last far longer than the search
// of a seat, which looks at 64 deques in each of its rounds.
void pause_until_seats_sleep() noexcept {
    for (std::uint32_t pause = 0; pause < std::uint32_t{1} << 16; ++pause)
        CRUCIBLE_SPIN_PAUSE;
}

void wait_for_helper(Atomic<bool> const& has_helper) noexcept {
    wait_for("the helper of a small run", [&has_helper]() noexcept { return has_helper.load_acquire(); });
}

// Joins one time, and returns when another member ran the second half, which
// sets the flag.  So one seat of a host of sleepers wakes, runs a short job,
// and searches.
void join_with_a_helper(Worker& caller, Atomic<bool>& has_helper) noexcept {
    caller.join_waiting_halves(
        kTestRunner, "the first half waits until another member runs the second one",
        [&has_helper](Worker& /*worker*/) noexcept { wait_for_helper(has_helper); },
        [&has_helper](Worker& /*worker*/) noexcept { has_helper.store_release(true); });
}

// Two callers join at the same time while one seat searches and 63 sleep.  A
// search reads 64 deques in each of its rounds, so it lasts much longer than
// the two posts, and both posts count the one searcher.  It takes one of the
// two halves.  Each half waits until both stolen halves run, so a round ends
// only when the searcher wakes a second seat for the half that it leaves.
void test_the_last_searcher_wakes_a_seat_for_a_left_half() {
    constexpr std::size_t kJoiners = 2;
    constexpr std::uint32_t kRounds = 200;
    ::fixy::Box<Host> const host = mint_host();
    Host const& shared = *host;
    Atomic<std::uint64_t> released{0};
    Atomic<std::uint64_t> started{0};
    Atomic<std::uint64_t> ended{0};
    auto const joiner = [&shared, &released, &started, &ended](::fixy::thread::BesideIndex index) noexcept {
        auto const body = [&released, &started, &ended, index](Worker& caller) noexcept {
            for (std::uint64_t round = 1; round <= kRounds; ++round) {
                if (index.raw() == 0) {
                    pause_until_seats_sleep();
                    Atomic<bool> has_helper{false};
                    join_with_a_helper(caller, has_helper);
                    released.store_release(round);
                }
                wait_for("the one searcher of a round",
                         [&released, round]() noexcept { return released.load_acquire() >= round; });
                auto const run_both = [&started, round]() noexcept {
                    wait_for("the thieves of two joins that counted one searcher",
                             [&started, round]() noexcept { return started.load_acquire() >= kJoiners * round; });
                };
                caller.join_waiting_halves(
                    kTestRunner, "each half waits until the thieves of both joins run",
                    [&run_both](Worker& /*worker*/) noexcept { run_both(); },
                    [&started, &run_both](Worker& /*worker*/) noexcept {
                        static_cast<void>(started.fetch_add_acq_rel(1));
                        run_both();
                    });
                static_cast<void>(ended.fetch_add_acq_rel(1));
                wait_for("the end of both joins of a round",
                         [&ended, round]() noexcept { return ended.load_acquire() >= kJoiners * round; });
            }
            return true;
        };
        CRUCIBLE_FATAL_INVARIANT(shared.run(RunCtx{eff::testing::bg()}, body));
    };
    int const joined =
        ::fixy::thread::run_beside_each(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                        ::fixy::thread::BesideCount<kJoiners>::check(kJoiners).expect("two joiners"),
                                        joiner, []() noexcept { return 1; })
            .expect("the test starts the joiners");
    CRUCIBLE_FATAL_INVARIANT(joined == 1);
    ::fixy::check::pass(kTestRunner, "  two joins that counted one searcher each get a thief, {} times\n", kRounds);
}

// The futex wakes of kSmallRuns runs of body on a host of sleepers.  The body
// sets the flag from its helper.
constexpr std::uint64_t kSmallRuns = 200;
template <class Body>
[[nodiscard]] std::uint64_t count_wakes_of_small_runs(Host const& host, Body const& body) noexcept {
    std::uint64_t const before = host.count_wakes(kSnapshot);
    for (std::uint64_t round = 0; round < kSmallRuns; ++round) {
        pause_until_seats_sleep();
        bool const has_ended = host.run(RunCtx{eff::testing::bg()}, [&body](Worker& caller) noexcept {
            Atomic<bool> has_helper{false};
            body(caller, has_helper);
            return has_helper.load_acquire();
        });
        CRUCIBLE_FATAL_INVARIANT(has_ended);
    }
    return host.count_wakes(kSnapshot) - before;
}

// A loop of two ranges and a join on a host of 64 seats need one helper.  Each
// run makes at most two futex wakes: the helper, and the caller when it parked
// before the helper ended.  So the wakes of a small run do not grow with the
// seats.
void test_a_small_run_wakes_one_helper() {
    ::fixy::Box<Host> const host = mint_host();
    std::uint64_t const loop_wakes =
        count_wakes_of_small_runs(*host, [](Worker& caller, Atomic<bool>& has_helper) noexcept {
            cc::TaskScope scope{};
            auto const grain = [&has_helper](Worker& /*worker*/, GrainId at) noexcept {
                if (at.raw() == 0) {
                    wait_for_helper(has_helper);
                } else {
                    has_helper.store_release(true);
                }
            };
            bool const is_complete =
                caller
                    .for_each_waiting_grain(kTestRunner, "grain 0 waits until a helper runs grain 1", scope,
                                            ::foundation::core::GrainPlan<1>{::fixy::ElementCount{2}}, grain)
                    .is_ok();
            CRUCIBLE_FATAL_INVARIANT(is_complete);
        });
    std::uint64_t const join_wakes = count_wakes_of_small_runs(*host, join_with_a_helper);
    CRUCIBLE_FATAL_INVARIANT(loop_wakes <= 2 * kSmallRuns && join_wakes <= 2 * kSmallRuns);
    ::fixy::check::pass(kTestRunner, "  {} loops of 2 ranges make {} wakes and {} joins make {} on {} seats\n",
                        kSmallRuns, loop_wakes, kSmallRuns, join_wakes, kSeats);
}

// Each seat of a host of at most kMostSpinningWorkers seats spins before its
// park, and each seat of a larger host parks with the zero budget.
void test_a_large_host_parks_with_no_spin() {
    constexpr std::uint32_t kMostSpinning = 16;
    static_assert(Host::Pool::kMostSpinningWorkers == kMostSpinning);
    ::fixy::Box<Host> const spinning = mint_host_of(cc::WorkerCount{kMostSpinning});
    ::fixy::Box<Host> const parking = mint_host_of(cc::WorkerCount{kMostSpinning + 1});
    CRUCIBLE_FATAL_INVARIANT(spinning->workers() == kMostSpinning && parking->workers() == kMostSpinning + 1);
    CRUCIBLE_FATAL_INVARIANT(spinning->park_budget().spin_ticks().raw() != 0);
    CRUCIBLE_FATAL_INVARIANT(parking->park_budget() == ::foundation::os::WaitBudget::zero());
    ::fixy::check::pass(kTestRunner, "  a host of {} seats spins before a park, and a host of {} seats does not\n",
                        kMostSpinning, kMostSpinning + 1);
}

// The CPUs that the calling thread can use.
[[nodiscard]] ::fixy::AffinityMask read_own_cpus() noexcept {
    return ::fixy::sched::read_affinity(RunCtx{eff::testing::bg()},
                                        crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>)
        .expect("the kernel gives the mask of the thread");
}

// The options of threads on the first two CPUs of the process, or on its only one.
[[nodiscard]] ::fixy::thread::ThreadOptions options_of_two_cpus() noexcept {
    ::fixy::thread::ThreadOptions options{};
    for (::fixy::CpuIndex const cpu : read_own_cpus()) {
        if (options.affinity.popcount() == 2) break;
        options.affinity = ::fixy::AffinityLattice::join(
            options.affinity,
            ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a mask has a mask of its own"));
    }
    return options;
}

// The start of a host measures no wake cost, because its caller waits for it.  A seat with a
// CPU of its own then spins for kShortSpin, and four seats on two CPUs spin for the shorter
// default.  The steal share of the host can shorten both.  A seat of a later host spins for a
// wake cost that a source measured.
void test_a_host_starts_with_no_measure_of_a_wake() {
    namespace os = ::foundation::os;
    os::TickRate const rate = os::tick_rate_of_process(kSnapshot);
    ::fixy::Box<Host> const first = mint_host_of(cc::WorkerCount{1});
    ::fixy::Box<Host> const crowded =
        cc::mint_pool_host<kSeats, kSlots>(PoolCtx{eff::testing::bg()}, options_of_two_cpus(),
                                           cc::WorkerPlan<kSeats>::flat(cc::WorkerCount{4}))
            .expect("the test starts each seat of the host");
    os::WaitFacts facts = os::wait_facts_of_process(kSnapshot);
    CRUCIBLE_FATAL_INVARIANT(facts.wake.is_none());
    CRUCIBLE_FATAL_INVARIANT(crowded->park_budget() == os::wait_budget_of(facts, rate));
    facts.wake = ::foundation::core::some(os::WaitNanoseconds{std::uint64_t{os::kShortSpin.nanoseconds}});
    bool const has_two_cpus = read_own_cpus().popcount() >= 2;
    CRUCIBLE_FATAL_INVARIANT((first->park_budget() == os::wait_budget_of(facts, rate)) == has_two_cpus);

    CRUCIBLE_FATAL_INVARIANT(::fixy::time::fix_wake_cost_from_profile(os::WaitNanoseconds{std::uint64_t{4200}}));
    ::fixy::Box<Host> const second = mint_host_of(cc::WorkerCount{4});
    CRUCIBLE_FATAL_INVARIANT(second->park_budget() == os::wait_budget_of_process(kSnapshot)
                             && !(second->park_budget() == first->park_budget()));
    ::fixy::check::pass(kTestRunner,
                        "  the start of a host measures no wake cost, and a later host takes a known one\n");
}

// A seat stays after its part of a call only when it holds no CPU that another member needs.
// So no seat stays when four seats get two CPUs, when a thread with two CPUs starts four
// seats, or in a large host.  One seat beside its caller stays when the process has two CPUs
// and no CPU limit.
void test_no_seat_stays_on_a_shared_cpu() {
    ::fixy::Box<Host> const given =
        cc::mint_pool_host<kSeats, kSlots>(PoolCtx{eff::testing::bg()}, options_of_two_cpus(),
                                           cc::WorkerPlan<kSeats>::flat(cc::WorkerCount{4}))
            .expect("the test starts each seat of the host");
    CRUCIBLE_FATAL_INVARIANT(given->stay_budget() == ::foundation::os::WaitBudget::zero());
    auto const start_beside_few_cpus = [](::fixy::thread::BesideIndex /*index*/) noexcept {
        ::fixy::Box<Host> const taken = mint_host_of(cc::WorkerCount{4});
        CRUCIBLE_FATAL_INVARIANT(taken->stay_budget() == ::foundation::os::WaitBudget::zero());
    };
    bool const has_started =
        ::fixy::thread::run_beside_each(PoolCtx{eff::testing::bg()}, options_of_two_cpus(),
                                        ::fixy::thread::BesideCount<1>::check(1).expect("one starter"),
                                        start_beside_few_cpus, []() noexcept { return true; })
            .expect("the test starts the thread with two CPUs");
    ::fixy::Box<Host> const large = mint_host_of(cc::WorkerCount{17});
    ::fixy::Box<Host> const alone = mint_host_of(cc::WorkerCount{1});
    CRUCIBLE_FATAL_INVARIANT(has_started && large->stay_budget() == ::foundation::os::WaitBudget::zero());
    bool const has_two_cpus = read_own_cpus().popcount() >= 2;
    bool const has_no_limit = ::foundation::os::cpu_allowance_of_process(kSnapshot).expect("a host reads the limit")
                           == ::foundation::os::CpuAllowance::each_cpu;
    CRUCIBLE_FATAL_INVARIANT((alone->stay_budget().spin_ticks().raw() != 0) == (has_two_cpus && has_no_limit));
    ::fixy::check::pass(kTestRunner, "  no seat stays on a CPU that another seat can need\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTestRunner, "test_pool_wakes:\n");
    test_a_host_starts_with_no_measure_of_a_wake();
    test_a_large_host_parks_with_no_spin();
    test_no_seat_stays_on_a_shared_cpu();
    test_the_last_searcher_wakes_a_seat_for_a_left_half();
    test_a_small_run_wakes_one_helper();
    ::fixy::check::pass(kTestRunner, "test_pool_wakes: ALL PASSED\n");
    return 0;
}
