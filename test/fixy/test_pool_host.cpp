// Tests of the long-lived pool of fixy/concurrent/PoolHost.h.
//
// Each test mints a host whose seats start one time, and runs bodies through
// host.run: from the main thread, from more caller threads than the host has
// caller slots, and from inside a grain that a seat runs.  A grain also runs
// its own joins on its worker.  A nested run on a host whose one slot the run
// holds runs alone, where a wait for a free slot would never end.  A reduce
// through the host gives the bits of the reduce of a scoped pool.  A host that
// ends right after its last run stops and joins its seats, a host whose seats
// cannot start gives the refusal, and seat k takes the CPU k of a mask.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Philox.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
using ::foundation::core::Atomic;

constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};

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

// The places of the workers: eight in each group, one node.
[[nodiscard]] ::fixy::FixedArray<cc::WorkerPlace, kMostWorkers> places_of_each() noexcept {
    ::fixy::FixedArray<cc::WorkerPlace, kMostWorkers> places{};
    for (::fixy::Index<kMostWorkers> const at : ::foundation::core::IndexRange<kMostWorkers>{}) {
        std::uint16_t const group = ::fixy::narrow<std::uint16_t>(at.raw() / 8).expect("a group of 16 workers");
        places.set(at, cc::WorkerPlace{.group = cc::PlaceGroup{group}, .node = cc::PlaceNode{0}});
    }
    return places;
}

// The Box of a host of count workers.
[[nodiscard]] ::fixy::Box<Host> mint_host(std::size_t count) noexcept {
    ::fixy::FixedArray<cc::WorkerPlace, kMostWorkers> const places = places_of_each();
    return cc::mint_pool_host<kMostWorkers, kSlots>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                    places.view().window(0, count).expect("a count of at most 16"))
        .expect("the test starts each seat of the host");
}

// Adds the leaves of the fib tree of n: fib(n + 1) leaves.
template <class W>
void count_fib_leaves(W& worker, std::uint32_t n, Atomic<std::uint64_t>& leaves) noexcept {
    if (n < 2) {
        static_cast<void>(leaves.fetch_add_acq_rel(1));
        return;
    }
    worker.join([n, &leaves](W& left) noexcept { count_fib_leaves(left, n - 1, leaves); },
                [n, &leaves](W& right) noexcept { count_fib_leaves(right, n - 2, leaves); });
}

void test_a_run_counts_each_leaf() {
    constexpr std::uint64_t kLeaves = 75025;  // fib(25): the leaves of the tree of 24
    ::fixy::Box<Host> const host = mint_host(8);
    RunCtx const ctx{eff::testing::bg()};
    for (std::uint32_t round = 0; round < 4; ++round) {
        Atomic<std::uint64_t> leaves{0};
        bool const has_counted = host->run(ctx, [&leaves](Worker& caller) noexcept {
            count_fib_leaves(caller, 24, leaves);
            // A caller is the worker of a caller slot, after the 8 seats.
            return caller.index() >= 8 && leaves.load_acquire() == kLeaves;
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
            Atomic<std::uint64_t> leaves{0};
            std::uint64_t const counted = shared.run(ctx, [&leaves](Worker& visitor) noexcept {
                count_fib_leaves(visitor, 19, leaves);
                return leaves.load_acquire();
            });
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
    Atomic<std::uint64_t> leaves{0};
    RunCtx const ctx{eff::testing::bg()};
    bool const is_complete = host->run(ctx, [&leaves](Worker& caller) noexcept {
        cc::TaskScope scope{};
        auto const grain = [&leaves](Worker& worker, std::size_t /*grain*/) noexcept {
            count_fib_leaves(worker, 15, leaves);
        };
        return caller.for_each_grain(scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kGrains}}, grain)
            .is_ok();
    });
    CRUCIBLE_FATAL_INVARIANT(is_complete && leaves.load_acquire() == kGrains * kLeaves);
    ::fixy::check::pass(kTestRunner, "  {} grains each join a tree of {} leaves on the worker of the grain\n", kGrains,
                        kLeaves);
}

// Each grain of a run makes a second run on the same host.  On a host of
// four slots some nested runs claim a slot, and the others run alone.
template <std::size_t Slots>
[[nodiscard]] bool run_nested_runs(std::size_t workers) noexcept {
    using NestedHost = cc::PoolHost<kMostWorkers, Slots>;
    using NestedWorker = cc::PoolWorker<kMostWorkers, Slots>;
    constexpr std::size_t kGrains = 16;
    constexpr std::uint64_t kLeaves = 987;  // fib(16): the leaves of the tree of 15
    ::fixy::FixedArray<cc::WorkerPlace, kMostWorkers> const places = places_of_each();
    ::fixy::Box<NestedHost> const host =
        cc::mint_pool_host<kMostWorkers, Slots>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                places.view().window(0, workers).expect("a count of at most 16"))
            .expect("the test starts each seat of the host");
    NestedHost const& shared = *host;
    Atomic<std::uint64_t> mismatches{0};
    RunCtx const ctx{eff::testing::bg()};
    bool const is_complete = shared.run(ctx, [&shared, &mismatches](NestedWorker& caller) noexcept {
        cc::TaskScope scope{};
        auto const grain = [&shared, &mismatches](NestedWorker& /*worker*/, std::size_t /*grain*/) noexcept {
            RunCtx const inner{eff::testing::bg()};
            Atomic<std::uint64_t> leaves{0};
            std::uint64_t const counted = shared.run(inner, [&leaves](NestedWorker& visitor) noexcept {
                count_fib_leaves(visitor, 15, leaves);
                return leaves.load_acquire();
            });
            if (counted != kLeaves) static_cast<void>(mismatches.fetch_add_acq_rel(1));
        };
        return caller.for_each_grain(scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kGrains}}, grain)
            .is_ok();
    });
    return is_complete && mismatches.load_acquire() == 0;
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

// Seat k takes the CPU k of the mask under OneCpuEach, modulo the count of the
// CPUs, and the options of each other placement stay as they are.
void test_each_seat_takes_one_cpu_of_the_mask() {
    namespace lattices = ::foundation::algebra::lattices;
    using lattices::CpuIndex;
    lattices::AffinityMask mask{};
    for (std::uint32_t const cpu : ::fixy::FixedArray<std::uint32_t, 3>{2u, 5u, 9u}) {
        mask = lattices::AffinityLattice::join(mask, lattices::mask_of_cpu(CpuIndex{cpu}).expect("a CPU of the test"));
    }
    ::fixy::thread::ThreadOptions const each{.affinity = mask,
                                             .placement = ::fixy::thread::ThreadPlacement::OneCpuEach};
    std::uint32_t mismatches = 0;
    ::fixy::FixedArray<std::uint32_t, 4> const expected{2u, 5u, 9u, 2u};
    for (::fixy::Index<4> const seat : ::foundation::core::IndexRange<4>{}) {
        ::fixy::thread::ThreadOptions const one =
            cc::seat_options(each, ::fixy::narrow<std::uint32_t>(seat.raw()).expect("a seat of the test"));
        bool const is_one_cpu = one.placement == ::fixy::thread::ThreadPlacement::SharedMask
                             && one.affinity.popcount() == 1 && one.affinity.holds(CpuIndex{expected.at(seat)});
        if (!is_one_cpu) ++mismatches;
    }
    ::fixy::thread::ThreadOptions const shared{.affinity = mask};
    if (!(cc::seat_options(shared, 1).affinity == mask)) ++mismatches;
    CRUCIBLE_FATAL_INVARIANT(mismatches == 0);
    ::fixy::check::pass(kTestRunner, "  seat k takes the CPU k of a mask of three CPUs under OneCpuEach\n");
}

// The sum of the 256 doubles of one grain of a Philox stream, in a plain
// loop, so a sum of grains in another order gives other bits.
[[nodiscard]] double grain_sum(std::size_t grain) noexcept {
    double sum = 0.0;
    for (std::uint64_t position = 0; position < 256; ++position) {
        ::fixy::Philox4x32::Counter const block = ::fixy::Philox4x32::generate(grain * 256 + position, 7);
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

void test_a_reduce_gives_the_bits_of_the_scoped_pool() {
    ::fixy::FixedArray<cc::WorkerPlace, kMostWorkers> const places = places_of_each();
    double const scoped =
        cc::run_worker_pool<kMostWorkers>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                          places.view().window(0, 1).expect("one worker"),
                                          [](ScopedWorker& caller) noexcept { return reduce_grains(caller); })
            .expect("the test starts the scoped pool");
    std::uint64_t const reference = ::fixy::bit_cast<std::uint64_t>(scoped);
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

// A host ends right after a run, while its seats search or park, 64 times.
void test_a_host_ends_after_its_last_run() {
    RunCtx const ctx{eff::testing::bg()};
    std::uint64_t mismatches = 0;
    for (std::uint32_t round = 0; round < 64; ++round) {
        ::fixy::Box<Host> const host = mint_host(8);
        Atomic<std::uint64_t> leaves{0};
        std::uint64_t const counted = host->run(ctx, [&leaves](Worker& caller) noexcept {
            count_fib_leaves(caller, 12, leaves);
            return leaves.load_acquire();
        });
        if (counted != 233) ++mismatches;  // fib(13): the leaves of the tree of 12
    }
    CRUCIBLE_FATAL_INVARIANT(mismatches == 0);
    ::fixy::check::pass(kTestRunner, "  64 hosts end right after their run and join each seat\n");
}

// A host whose seats the thread door refuses gives the error of the first
// seat, and no seat started.
void test_a_refused_seat_gives_the_refusal() {
    ::fixy::FixedArray<cc::WorkerPlace, kMostWorkers> const places = places_of_each();
    auto refused = cc::mint_pool_host<kMostWorkers, kSlots>(PoolCtx{eff::testing::bg()},
                                                            ::fixy::thread::ThreadOptions{.guard_bytes = 0},
                                                            places.view().window(0, 4).expect("four workers"));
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
    test_a_host_ends_after_its_last_run();
    test_a_refused_seat_gives_the_refusal();
    ::fixy::check::pass(kTestRunner, "test_pool_host: ALL PASSED\n");
    return 0;
}
