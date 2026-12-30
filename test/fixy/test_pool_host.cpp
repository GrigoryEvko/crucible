// Tests of the long-lived pool of fixy/concurrent/PoolHost.h.
//
// Each test mints a host whose seats start one time, and runs bodies through
// host.run: from the main thread, from more caller threads than the host has
// caller slots, and from inside a grain that a seat runs.  A grain also runs
// its own joins on its worker.  A nested run on a host whose one slot the run
// holds runs alone, where a wait for a free slot would never end.  A reduce
// through the host, and a reduce that runs alone, give the bits of the reduce
// of a scoped pool.  In a child of a fork a run runs alone, the host counts
// no worker, and its end joins no seat.  A host that
// ends right after its last run stops and joins its seats, a host whose seats
// cannot start gives the refusal, and seat k of a flat plan takes the CPU k
// of a mask.  Each seat of a host on the plan of this host has the mask of
// the plan.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Topology.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Philox.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Ctx.h>

#include "../door_keys.h"

#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
using ::foundation::core::Atomic;

constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};
// The bare tag of Nondet of a read of the member that runs a worker.
constexpr eff::cap::Nondet kSnapshot = eff::testing::test().nondet;

// A context that mints a host.
using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// A context that runs on a host: it parks, and it owns no Nondet, because the
// result of a run does not depend on the schedule.
using RunCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;

constexpr std::size_t kMostWorkers = 16;
constexpr std::size_t kSlots = 4;
using Host = cc::PoolHost<kMostWorkers, kSlots>;
using Worker = cc::PoolWorker<kMostWorkers, kSlots>;
using ScopedWorker = cc::PoolWorker<kMostWorkers, 0>;

// The flat plan of count workers.
[[nodiscard]] cc::WorkerPlan<kMostWorkers> flat_plan(std::size_t count) noexcept {
    return cc::WorkerPlan<kMostWorkers>::flat(
        cc::WorkerCount{::fixy::narrow<std::uint32_t>(count).expect("a count of at most 16")});
}

// The Box of a host of count workers of a flat plan.
[[nodiscard]] ::fixy::Box<Host> mint_host(std::size_t count) noexcept {
    return cc::mint_pool_host<kMostWorkers, kSlots>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                    flat_plan(count))
        .expect("the test starts each seat of the host");
}

// The leaves of the fib tree of n: fib(n + 1) leaves, as the sum of the values of two halves.
template <class W>
[[nodiscard]] std::uint64_t count_fib_leaves(W& worker, std::uint32_t n) noexcept {
    if (n < 2) return 1;
    auto const [near, far] = worker.join([n](W& left) noexcept { return count_fib_leaves(left, n - 1); },
                                         [n](W& right) noexcept { return count_fib_leaves(right, n - 2); });
    return near + far;
}

void test_a_run_counts_each_leaf() {
    constexpr std::uint64_t kLeaves = 75025;  // fib(25): the leaves of the tree of 24
    ::fixy::Box<Host> const host = mint_host(8);
    RunCtx const ctx{eff::testing::bg()};
    for (std::uint32_t round = 0; round < 4; ++round) {
        bool const has_counted = host->run(ctx, [](Worker& caller) noexcept {
            // A caller is the worker of a caller slot, after the 8 seats.
            return count_fib_leaves(caller, 24) == kLeaves && caller.index(kSnapshot) >= 8;
        });
        CRUCIBLE_FATAL_INVARIANT(has_counted);
    }
    ::fixy::check::pass(kTestRunner, "  4 runs on one host of 8 seats count each of {} leaves\n", kLeaves);
}

// Eight caller threads run at the same time on a host of four caller slots,
// so a caller that finds each slot claimed runs alone.
void test_more_callers_than_slots() {
    constexpr std::uint64_t kLeaves = 6765;  // fib(20): the leaves of the tree of 19
    constexpr std::size_t kCallers = 8;
    ::fixy::Box<Host> const host = mint_host(4);
    Host const& shared = *host;
    Atomic<std::uint64_t> mismatches{0};
    auto const caller = [&shared, &mismatches](::fixy::thread::BesideIndex /*index*/) noexcept {
        RunCtx const ctx{eff::testing::bg()};
        for (std::uint32_t round = 0; round < 16; ++round) {
            std::uint64_t const counted =
                shared.run(ctx, [](Worker& visitor) noexcept { return count_fib_leaves(visitor, 19); });
            if (counted != kLeaves) static_cast<void>(mismatches.fetch_add_acq_rel(1));
        }
    };
    int const joined =
        ::fixy::thread::run_beside_each(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                        ::fixy::thread::BesideCount<kCallers>::check(kCallers).expect("eight callers"),
                                        caller, []() noexcept { return 1; })
            .expect("the test starts the caller threads");
    CRUCIBLE_FATAL_INVARIANT(joined == 1 && mismatches.load_acquire() == 0);
    ::fixy::check::pass(kTestRunner, "  {} callers on {} caller slots each count {} leaves in 16 runs\n", kCallers,
                        kSlots, kLeaves);
}

// A grain runs the joins of its own work on the worker that runs the grain.
void test_nested_work_runs_on_the_worker_of_the_grain() {
    constexpr std::size_t kGrains = 16;
    constexpr std::uint64_t kLeaves = 987;  // fib(16): the leaves of the tree of 15
    ::fixy::Box<Host> const host = mint_host(4);
    RunCtx const ctx{eff::testing::bg()};
    ::fixy::HeapArray<std::uint64_t> const leaves = host->run(ctx, [](Worker& caller) noexcept {
        cc::TaskScope const scope{};
        return caller
            .map_grains(
                eff::testing::test().alloc, scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kGrains}},
                [](Worker& worker, ::foundation::core::GrainId) noexcept { return count_fib_leaves(worker, 15); })
            .expect("a loop with no cancel ends");
    });
    CRUCIBLE_FATAL_INVARIANT(leaves.size() == kGrains);
    for (std::uint64_t const counted : leaves)
        CRUCIBLE_FATAL_INVARIANT(counted == kLeaves);
    ::fixy::check::pass(kTestRunner, "  {} grains each join a tree of {} leaves on the worker of the grain\n", kGrains,
                        kLeaves);
}

// The error of a grain whose nested run gave another count.
enum class WrongCount : std::uint8_t {
    of_the_nested_run,
};

// Each grain of a run makes a second run on the same host.  On a host of
// four slots some nested runs claim a slot, and the others run alone.
template <std::size_t Slots>
[[nodiscard]] bool run_nested_runs(std::size_t workers) noexcept {
    using NestedHost = cc::PoolHost<kMostWorkers, Slots>;
    using NestedWorker = cc::PoolWorker<kMostWorkers, Slots>;
    constexpr std::size_t kGrains = 16;
    constexpr std::uint64_t kLeaves = 987;  // fib(16): the leaves of the tree of 15
    ::fixy::Box<NestedHost> const host =
        cc::mint_pool_host<kMostWorkers, Slots>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                flat_plan(workers))
            .expect("the test starts each seat of the host");
    NestedHost const& shared = *host;
    RunCtx const ctx{eff::testing::bg()};
    // A grain fails with the wrong count of its nested run.
    return shared.run(ctx, [&shared](NestedWorker& caller) noexcept {
        cc::TaskScope const scope{};
        auto const grain =
            [&shared](NestedWorker&,
                      ::foundation::core::GrainId) noexcept -> ::fixy::Result<::foundation::core::Unit, WrongCount> {
            RunCtx const inner{eff::testing::bg()};
            std::uint64_t const counted =
                shared.run(inner, [](NestedWorker& visitor) noexcept { return count_fib_leaves(visitor, 15); });
            if (counted != kLeaves) return ::fixy::err(WrongCount::of_the_nested_run);
            return ::foundation::core::Unit{};
        };
        return caller.for_each_grain(scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kGrains}}, grain)
            .is_ok();
    });
}

void test_a_nested_run_ends() {
    CRUCIBLE_FATAL_INVARIANT(run_nested_runs<kSlots>(4));
    ::fixy::check::pass(kTestRunner, "  16 grains on a host of 4 slots each make a nested run that ends\n");
}

// The run holds the one slot of the host, so each nested run finds no free
// slot and runs alone.  A nested run that waited for a free slot would wait
// for the end of the run that holds it, which waits for the grain.
void test_a_nested_run_on_a_full_host_runs_alone() {
    for (std::uint32_t round = 0; round < 8; ++round) {
        CRUCIBLE_FATAL_INVARIANT(run_nested_runs<1>(4));
    }
    ::fixy::check::pass(kTestRunner, "  8 runs on a host of one slot each make 16 nested runs that run alone\n");
}

// Seat k of a flat plan takes the CPU k of the mask under OneCpuEach, modulo
// the count of the CPUs, and the options of each other placement stay as they
// are.
void test_each_seat_takes_one_cpu_of_the_mask() {
    namespace lattices = ::foundation::algebra::lattices;
    using lattices::CpuIndex;
    lattices::AffinityMask mask{};
    for (std::uint32_t const cpu : ::fixy::FixedArray<std::uint32_t, 3>{2u, 5u, 9u}) {
        mask = lattices::AffinityLattice::join(mask, lattices::mask_of_cpu(CpuIndex{cpu}).expect("a CPU of the test"));
    }
    ::fixy::thread::ThreadOptions const each{.affinity = mask,
                                             .placement = ::fixy::thread::ThreadPlacement::OneCpuEach};
    cc::WorkerPlan<kMostWorkers> const plan = flat_plan(4);
    std::uint32_t mismatches = 0;
    ::fixy::FixedArray<std::uint32_t, 4> const expected{2u, 5u, 9u, 2u};
    for (::fixy::Index<4> const seat : ::foundation::core::IndexRange<4>{}) {
        ::fixy::thread::ThreadOptions const one =
            cc::seat_options(plan, each, ::fixy::narrow<std::uint32_t>(seat.raw()).expect("a seat of the test"));
        bool const is_one_cpu = one.placement == ::fixy::thread::ThreadPlacement::SharedMask
                             && one.affinity.popcount() == 1 && one.affinity.holds(CpuIndex{expected.at(seat)});
        if (!is_one_cpu) ++mismatches;
    }
    ::fixy::thread::ThreadOptions const shared{.affinity = mask};
    ::fixy::thread::ThreadOptions const kept = cc::seat_options(plan, shared, 1);
    if (!(kept.affinity == mask) || kept.placement != ::fixy::thread::ThreadPlacement::SharedMask) ++mismatches;
    CRUCIBLE_FATAL_INVARIANT(mismatches == 0);
    ::fixy::check::pass(kTestRunner, "  seat k takes the CPU k of a mask of three CPUs under OneCpuEach\n");
}

// The sum of the 256 doubles of one grain of a Philox stream, in a plain
// loop, so a sum of grains in another order gives other bits.
[[nodiscard]] double grain_sum(::foundation::core::GrainId grain) noexcept {
    double sum = 0.0;
    for (std::uint64_t position = 0; position < 256; ++position) {
        ::fixy::Philox4x32::Counter const block = ::fixy::Philox4x32::generate(grain.raw() * 256 + position, 7);
        std::uint32_t const word = block.at(::foundation::core::index<0>());
        sum += static_cast<double>(word) * 0x1p-32 - 0.5;
    }
    return sum;
}

// The reduce of the grains through a worker of either pool.
template <class W>
[[nodiscard]] double reduce_grains(W& worker) noexcept {
    constexpr std::size_t kGrains = 1500;
    cc::TaskScope scope{};
    return worker
        .template reduce_grains<kGrains>(scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kGrains}},
                                         grain_sum, [](double left, double right) noexcept { return left + right; })
        .expect("a loop with no cancel ends")
        .expect("a plan of grains gives a sum");
}

// The bits of the reduce through a scoped pool of one worker.
[[nodiscard]] std::uint64_t reduce_bits_of_scoped_pool() noexcept {
    double const scoped =
        cc::run_worker_pool<kMostWorkers>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, flat_plan(1),
                                          [](ScopedWorker& caller) noexcept { return reduce_grains(caller); })
            .expect("the test starts the scoped pool");
    return ::fixy::bit_cast<std::uint64_t>(scoped);
}

void test_a_reduce_gives_the_bits_of_the_scoped_pool() {
    std::uint64_t const reference = reduce_bits_of_scoped_pool();
    std::uint64_t mismatches = 0;
    RunCtx const ctx{eff::testing::bg()};
    for (std::size_t const count : ::fixy::FixedArray<std::size_t, 4>{1u, 2u, 8u, 16u}) {
        ::fixy::Box<Host> const host = mint_host(count);
        for (std::uint32_t run = 0; run < 3; ++run) {
            double const sum = host->run(ctx, [](Worker& caller) noexcept { return reduce_grains(caller); });
            if (::fixy::bit_cast<std::uint64_t>(sum) != reference) ++mismatches;
        }
    }
    CRUCIBLE_FATAL_INVARIANT(mismatches == 0);
    ::fixy::check::pass(kTestRunner, "  a reduce through hosts of 1 to 16 seats gives the bits of the scoped pool\n");
}

// The run holds the one slot of the host, so the nested run finds no free
// slot and runs alone: its worker holds no member of the pool, and each join
// and each split runs inline.  The bits of a reduce come only from the plan of
// the grains, so the reduce that runs alone gives the bits of the scoped pool.
void test_a_reduce_that_runs_alone_gives_the_bits_of_the_scoped_pool() {
    using OneSlotHost = cc::PoolHost<kMostWorkers, 1>;
    using OneSlotWorker = cc::PoolWorker<kMostWorkers, 1>;
    std::uint64_t const reference = reduce_bits_of_scoped_pool();
    ::fixy::Box<OneSlotHost> const host =
        cc::mint_pool_host<kMostWorkers, 1>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, flat_plan(4))
            .expect("the test starts each seat of the host");
    OneSlotHost const& shared = *host;
    RunCtx const ctx{eff::testing::bg()};
    bool const is_alone_with_the_bits = shared.run(ctx, [&shared, reference](OneSlotWorker& /*caller*/) noexcept {
        RunCtx const inner{eff::testing::bg()};
        return shared.run(inner, [reference](OneSlotWorker& alone) noexcept {
            bool const is_alone = alone.index(kSnapshot) >= kMostWorkers + 1;
            double const sum = reduce_grains(alone);
            return is_alone && ::fixy::bit_cast<std::uint64_t>(sum) == reference;
        });
    });
    CRUCIBLE_FATAL_INVARIANT(is_alone_with_the_bits);
    ::fixy::check::pass(kTestRunner, "  a reduce that runs alone gives the bits of the scoped pool\n");
}

// In a child of a fork the seats of a host run only in the parent.  So a run
// in the child runs alone and gives the bits of the scoped pool, the host
// counts no worker, and its end joins no seat: a join there would wait for
// ever, and the child would not reach its message.  The parent then runs on
// the host as before.
void test_a_child_sees_no_seat() {
    std::uint64_t const reference = reduce_bits_of_scoped_pool();
    ::fixy::Box<Host> host = mint_host(8);
    ::fixy::check::expect_dies(
        kTestRunner,
        [&host, reference] noexcept {
            RunCtx const ctx{eff::testing::bg()};
            bool const is_alone_with_the_bits = host->run(ctx, [reference](Worker& alone) noexcept {
                bool const is_alone = alone.index(kSnapshot) >= kMostWorkers + kSlots;
                return is_alone && ::fixy::bit_cast<std::uint64_t>(reduce_grains(alone)) == reference;
            });
            std::uint32_t const workers = host->workers();
            { ::fixy::Box<Host> const ended = std::move(host); }
            ::fixy::fatal("the child ran {}, counted {} workers and ended the host",
                          is_alone_with_the_bits ? ::fixy::TextView{"alone with the bits"}
                                                 : ::fixy::TextView{"on the seats"},
                          workers);
        },
        "the child ran alone with the bits, counted 0 workers and ended the host");
    RunCtx const ctx{eff::testing::bg()};
    double const sum = host->run(ctx, [](Worker& caller) noexcept { return reduce_grains(caller); });
    CRUCIBLE_FATAL_INVARIANT(host->workers() == 8 && ::fixy::bit_cast<std::uint64_t>(sum) == reference);
    ::fixy::check::pass(kTestRunner, "  a child of a fork runs alone on a host, and ends it with no join\n");
}

// A context that reads the affinity mask of its thread.
using MaskCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;

// The plan of at most eight workers on the cores of the CPUs of this process,
// with no worker for the caller.
[[nodiscard]] cc::HostPlan<kMostWorkers> plan_of_this_host() noexcept {
    MaskCtx const ctx{eff::testing::bg()};
    ::fixy::topology::AffinityMask const allowed =
        ::fixy::sched::read_affinity(ctx, crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>)
            .expect("the kernel gives the mask of the thread");
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    ::fixy::topology::Topology const& topology = *::fixy::concurrent::ParallelismRule::load_host_topology(startup);
    return cc::build_host_plan<kMostWorkers>(
               eff::testing::test().alloc, topology,
               ::fixy::topology::HostTrust::of_declaration(::fixy::topology::SmtDeclaration::trusted),
               cc::PoolCpus{.cores = allowed, .room = allowed, .starter = ::fixy::sched::read_current_cpu(startup)},
               cc::WorkerCount{8}, cc::CallerPlace::none)
        .expect("the process has a CPU that the probe saw online");
}

// The mask of the thread that ran a grain.
enum class SeatMask : std::uint8_t {
    of_no_seat,
    of_the_plan,
    other,
};

// Each seat of a host on the plan of this host has the mask of the plan, which holds
// its core, and a reduce through the host gives the bits of the scoped pool.  Each
// grain joins a tree, so the seats steal, and a grain that a seat runs reads the
// mask of its thread.  The schedule decides which seats run grains, so the
// test reads the mask of each grain on a seat.
void test_each_seat_has_its_mask_of_the_plan() {
    constexpr std::size_t kGrains = 64;
    cc::HostPlan<kMostWorkers> const plan = plan_of_this_host();
    ::fixy::Box<Host> const host =
        cc::mint_pool_host<kMostWorkers, kSlots>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, plan)
            .expect("the test starts each seat with its mask of the plan");
    RunCtx const ctx{eff::testing::bg()};
    ::fixy::HeapArray<SeatMask> const masks = host->run(ctx, [&plan](Worker& caller) noexcept {
        cc::TaskScope const scope{};
        auto const grain = [&plan](Worker& worker, ::foundation::core::GrainId) noexcept {
            // The joins give the other seats a part of the work.
            static_cast<void>(count_fib_leaves(worker, 12));
            std::uint32_t const member = worker.index(kSnapshot);
            if (member >= plan.count()) return SeatMask::of_no_seat;
            MaskCtx const reader{eff::testing::bg()};
            ::fixy::topology::AffinityMask const mask =
                ::fixy::sched::read_affinity(reader,
                                             crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>)
                    .expect("a seat reads the mask of its thread");
            bool const holds_its_core =
                plan.cpu_of(cc::RosterWorker{member}).is_some_and([&mask](::fixy::topology::CpuIndex cpu) noexcept {
                    return mask.holds(cpu);
                });
            bool const is_of_the_plan = plan.mask_of(cc::RosterWorker{member}) == ::fixy::some(mask);
            return holds_its_core && is_of_the_plan ? SeatMask::of_the_plan : SeatMask::other;
        };
        return caller
            .map_grains(eff::testing::test().alloc, scope,
                        ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kGrains}}, grain)
            .expect("a loop with no cancel ends");
    });
    std::uint64_t on_seats = 0;
    for (SeatMask const mask : masks) {
        CRUCIBLE_FATAL_INVARIANT(mask != SeatMask::other);
        if (mask == SeatMask::of_the_plan) ++on_seats;
    }
    double const sum = host->run(ctx, [](Worker& caller) noexcept { return reduce_grains(caller); });
    bool const has_the_bits = ::fixy::bit_cast<std::uint64_t>(sum) == reduce_bits_of_scoped_pool();
    CRUCIBLE_FATAL_INVARIANT(masks.size() == kGrains && has_the_bits);
    ::fixy::check::pass(kTestRunner, "  {} grains of {} ran on the seats of a plan of {} workers, each with its mask\n",
                        on_seats, kGrains, plan.count());
}

// The pauses of the long jobs of a round of a parked joiner: far more than the
// spin budget of a joiner, kJoinSpin of WorkerPool.h.
constexpr std::uint32_t kLongJobPauses = std::uint32_t{1} << 20;

// Spins for count pauses.
void spin_pauses(std::uint32_t count) noexcept {
    for (std::uint32_t pause = 0; pause < count; ++pause)
        CRUCIBLE_SPIN_PAUSE;
}

// Spins until the flag holds.
void spin_until_set(Atomic<bool> const& flag) noexcept {
    while (!flag.load_acquire())
        CRUCIBLE_SPIN_PAUSE;
}

// One round of a joiner that parks, on a pool of the caller and one other
// worker (the wait of a joiner of WorkerPool.h).  The caller joins a and b,
// and a waits until the other worker took b.  b joins c and d, and c waits
// until the caller took d.  d runs far longer than the spin budget, so the
// caller parks after d.  b then waits two times as long and joins e and f,
// and e waits until f starts.  Only the caller can take f.  So the round ends
// only when the post of f wakes the parked caller, and the open of b wakes
// it again.  A joiner that parks where no post reaches it leaves e waiting
// for ever.
template <class W>
void run_parked_joiner_round(W& caller) noexcept {
    Atomic<bool> has_b_started{false};
    Atomic<bool> has_d_started{false};
    Atomic<bool> has_f_started{false};
    constexpr ::fixy::thread::RawProbeReason kReason{
        "each first half waits until the other member runs the second one"};
    caller.join_waiting_halves(
        kTestRunner, kReason, [&has_b_started](W& /*worker*/) noexcept { spin_until_set(has_b_started); },
        [&has_b_started, &has_d_started, &has_f_started](W& thief) noexcept {
            has_b_started.store_release(true);
            thief.join_waiting_halves(
                kTestRunner, kReason, [&has_d_started](W& /*worker*/) noexcept { spin_until_set(has_d_started); },
                [&has_d_started](W& /*worker*/) noexcept {
                    has_d_started.store_release(true);
                    spin_pauses(kLongJobPauses);
                });
            spin_pauses(2 * kLongJobPauses);
            thief.join_waiting_halves(
                kTestRunner, kReason, [&has_f_started](W& /*worker*/) noexcept { spin_until_set(has_f_started); },
                [&has_f_started](W& /*worker*/) noexcept { has_f_started.store_release(true); });
        });
}

// A joiner whose spin budget passed after a long job parks in the roster, so
// the post of new work wakes it to help: the caller of a scoped pool of two
// workers, and a caller of a host of one seat, two rounds each.
void test_a_parked_joiner_takes_new_work() {
    for (std::uint32_t round = 0; round < 2; ++round) {
        bool const has_ended = cc::run_worker_pool<kMostWorkers>(PoolCtx{eff::testing::bg()},
                                                                 ::fixy::thread::ThreadOptions{}, flat_plan(2),
                                                                 [](ScopedWorker& caller) noexcept {
                                                                     run_parked_joiner_round(caller);
                                                                     return true;
                                                                 })
                                   .expect("the test starts the scoped pool");
        CRUCIBLE_FATAL_INVARIANT(has_ended);
    }
    ::fixy::Box<Host> const host = mint_host(1);
    RunCtx const ctx{eff::testing::bg()};
    for (std::uint32_t round = 0; round < 2; ++round) {
        bool const has_ended = host->run(ctx, [](Worker& caller) noexcept {
            run_parked_joiner_round(caller);
            return true;
        });
        CRUCIBLE_FATAL_INVARIANT(has_ended);
    }
    ::fixy::check::pass(kTestRunner,
                        "  a joiner parked after a long job takes the work of a post, on a pool and a host\n");
}

// A host ends right after a run, while its seats search or park, 64 times.
void test_a_host_ends_after_its_last_run() {
    RunCtx const ctx{eff::testing::bg()};
    std::uint64_t mismatches = 0;
    for (std::uint32_t round = 0; round < 64; ++round) {
        ::fixy::Box<Host> const host = mint_host(8);
        std::uint64_t const counted =
            host->run(ctx, [](Worker& caller) noexcept { return count_fib_leaves(caller, 12); });
        if (counted != 233) ++mismatches;  // fib(13): the leaves of the tree of 12
    }
    CRUCIBLE_FATAL_INVARIANT(mismatches == 0);
    ::fixy::check::pass(kTestRunner, "  64 hosts end right after their run and join each seat\n");
}

// A host whose seats the thread door refuses gives the error of the first
// seat, and no seat started.
void test_a_refused_seat_gives_the_refusal() {
    auto refused = cc::mint_pool_host<kMostWorkers, kSlots>(
        PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{.guard_bytes = 0}, flat_plan(4));
    bool const is_refused =
        std::move(refused).match([](::fixy::Box<Host> /*host*/) noexcept { return false; },
                                 [](cc::RefusedSeats seats) noexcept { return seats.started == 0; });
    CRUCIBLE_FATAL_INVARIANT(is_refused);
    ::fixy::check::pass(kTestRunner, "  a host whose seats cannot start gives the refusal\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTestRunner, "test_pool_host:\n");
    test_a_run_counts_each_leaf();
    test_more_callers_than_slots();
    test_nested_work_runs_on_the_worker_of_the_grain();
    test_a_nested_run_ends();
    test_a_nested_run_on_a_full_host_runs_alone();
    test_each_seat_takes_one_cpu_of_the_mask();
    test_a_reduce_gives_the_bits_of_the_scoped_pool();
    test_a_reduce_that_runs_alone_gives_the_bits_of_the_scoped_pool();
    test_a_child_sees_no_seat();
    test_each_seat_has_its_mask_of_the_plan();
    test_a_parked_joiner_takes_new_work();
    test_a_host_ends_after_its_last_run();
    test_a_refused_seat_gives_the_refusal();
    ::fixy::check::pass(kTestRunner, "test_pool_host: ALL PASSED\n");
    return 0;
}
