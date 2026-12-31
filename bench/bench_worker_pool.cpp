// Bench of the pool of fixy/concurrent/WorkerPool.h and of the host of
// fixy/concurrent/PoolHost.h: an empty loop of grains and a parallel walk, for
// 1, 2, 4 and 8 threads.
//
// One pool for each count
//   Each count of workers runs its rows inside one run_worker_pool, so the
//   workers start one time and each sample holds no thread start.  The walk
//   of waiting shards in bench/bench_parallel_pointwise.cpp starts and joins
//   its threads in each call, so the two benches set the pool against that
//   start: run both on one claim and compare the ratio of each walk to its
//   raw loop.  The row of the rule of that bench runs on a host, as the host
//   rows here do.
//
// One host for each count
//   The host rows mint one host of count - 1 seats for each count of 2 or
//   more, so the caller and the seats are count threads, as in the pool rows.
//   Each sample is one host.run that holds one loop: the claim of a caller
//   slot, the mint of the ends of its deque, the loop, and the free of the
//   slot.  So a host row minus the pool row of its count is the cost of one
//   run of a caller that is no worker.
//
// Rows
//   empty      a loop over 1024 grains with an empty body.  It gives the cost
//              of the splits, the steals and the joins of one parallel loop
//   can fail   the empty loop with a body that can give an error and never does: it
//              compares its grain with a bound that no grain passes.  A gap to
//              empty is the cost of an error of a grain: one load of the word of
//              the failure before each grain, and the test of each result
//   reduce     the walk: a reduce over the grains of two planes of 1024 x 1024
//              floats, 8 MiB in the L3 cache of one group.  Each grain of 16384
//              floats sums left + right in 8 lanes, and the tree of the grains
//              gives the result.  The pool of this bench has no door that splits
//              a region to write, so the walk reads its two planes and writes
//              no third one
//   first map  the time from the start of a walk to the least reading of the
//              clock in its maps: the posts and the wakes before the first
//              member runs.  Each map of this walk reads the clock one time
//   raw        the same sum as one loop on the measuring core, the reference
//              of the walk
//   grain      the sum of each grain in a plain loop on the measuring core,
//              so a gap between raw and reduce at 1 worker shows in the kernel
//              of a grain or in the pool
//   few        the empty loop in 3 ranges, for the counts of 4 and 8, so the
//              other workers sleep.  A gap to empty is the cost of a post
//              beside sleepers
//   join       a tree of joins with one grain of the walk in each leaf, for the
//              counts of 4 and 8.  The workers split it by steals
//   join idle  the same tree after 50 us in which the caller spins, so each
//              other worker sleeps before it.  A gap to join is the cost of
//              the wakes and of the way that the work takes to the workers
//   host empty, host reduce, host first map
//              the empty loop and the two walks, each in one host.run of the
//              caller on a host of count - 1 seats
//   far start  the time from the start of a walk of 2 workers to the first grain of
//              worker 1, whose core shares no L3 cache with the one of worker 0.  The
//              row takes its two cores itself, so it does not depend on the cores
//              that the claim gives to a pool.  Worker 1 alone starts the grains
//              that count, so no race of the workers stands in the time.  Each
//              cache line that a worker reads before its first grain shows in it
//   on 4 cores reduce
//              the walk of 8 workers on 4 cores.  The 7 started workers take the
//              cores in turns, and the caller runs on the measuring core.  A
//              worker that waits hot there holds the core of another one
//   callers 1, callers 4
//              a call of 3 ranges over 12 grains of the planes, on a host with
//              4 caller slots and up to 8 seats.  callers 1 is one caller
//              alone.  callers 4 is the same caller beside 3 callers that make
//              such calls over their own grains without a stop.  With 8 seats
//              the 12 ranges have 12 members, so a gap between the two rows
//              shows seats that the calls do not use
//
// Reports
//   Each row is a report, and the JSON tail gives it to loop bench and to the
//   speed check of a landing.  Each row other than a first map, a far start, a join
//   idle and an on 4 cores row comes from bench::Run: one call of its body in each
//   sample, after a warmup.  So it has the pause check and the steal of the cores of
//   the claim.  The others give their own samples (bench::report_of_samples), with no
//   pause check and no steal.  The first three of them time only a part of each turn,
//   which bench::Run cannot do.  In the last one the workers of a core interrupt each
//   other in each walk, so the pause check would refuse its windows.  A reduce row also gives a text line of raw p50 / reduce p50:
//   1.0 or more is a walk at least as fast as one core.
//
// Cores
//   The main thread is worker 0 on the CPU of slot 0 of the spread of the run,
//   and each Run pins it there too.  The other workers start with the
//   placement OneCpuEach over the CPUs of slots 1 to N - 1, so each worker has
//   a core of its own.  The pools and the hosts take flat plans, whose workers
//   have no CPU, so a seat of a host takes the CPU of its index in that mask
//   (seat_options of PoolHost.h), and seat k runs on slot k + 1.  With no
//   claim, the workers keep the affinity of the process, no Run pins, and the
//   bench marks its rows as noisy.
//
// New rows
//   A new row changes the code that the compiler makes for the other rows of this
//   program.  One more row on the far core made the row far start 15 to 18 %
//   slower with the same pool, and the speed check of a landing refused it.  So a
//   row for a new question goes into a program of its own, such as
//   bench_pool_birth.
//
// Command
//       python3 utils/bin/loop bench --cores 9 bench_worker_pool

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Philox.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;

// A context that runs a pool.
using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// The context of the doors that take the shape of a call from a test.
constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};

constexpr std::size_t kMostWorkers = 64;
using Worker = cc::PoolWorker<kMostWorkers, 0>;
constexpr std::size_t kHostSeats = 8;
using Host = cc::PoolHost<kHostSeats, 1>;
using Visitor = cc::PoolWorker<kHostSeats, 1>;
constexpr std::size_t kCallers = 4;
using CallerHost = cc::PoolHost<kHostSeats, kCallers>;
using HostCaller = cc::PoolWorker<kHostSeats, kCallers>;

constexpr std::size_t kSide = 1024;
constexpr std::size_t kUnits = kSide * kSide;
constexpr std::size_t kGrain = 16384;
constexpr std::size_t kWalkGrains = kUnits / kGrain;
constexpr std::size_t kEmptyGrains = 1024;
constexpr std::size_t kEmptySamples = 2000;
constexpr std::size_t kEmptyWarmup = 100;
constexpr std::size_t kWalkSamples = 200;
constexpr std::size_t kWalkWarmup = 10;
constexpr std::size_t kLanes = 8;
// The ranges of a call of a few row and of a callers row, and the grains of a
// call of a callers row.
constexpr cc::CallShape kFewRanges{.most_ranges = cc::RangeCount{3}};
constexpr std::size_t kCallerGrains = 12;
constexpr std::size_t kCallerSamples = 2000;
// The reports of a run: raw and grain, the empty, the can fail, the reduce and the first
// map of 4 pool counts, the few, the join and the join idle of 2 of them, the empty, the
// reduce and the first map of 3 host counts, the far start, the on 4 cores reduce, and the
// 2 rows of the callers.
constexpr std::size_t kReports = 2 + 4 * 4 + 3 * 2 + 3 * 3 + 2 + 2;
// The spin of the caller before each sample of the row join idle.
constexpr std::uint64_t kIdleNanos = 50000;

using RowName = ::fixy::FixedText<64>;

// The name of a row of a count of workers, such as "pool 8 workers walk".
[[nodiscard]] RowName row_name(std::size_t count, ::fixy::TextView kind) noexcept {
    RowName name{};
    static_cast<void>(
        ::fixy::format(name, "pool {} workers {}", count, kind).expect("the name of a row fits in 64 characters"));
    return name;
}

// The core of slot 0 of the claim, which each Run pins, or no value with no
// claim (the cores).
[[nodiscard]] ::fixy::Option<::fixy::CpuIndex> measuring_core_of(bench::Spread const& spread) noexcept {
    if (spread.source() != bench::SpreadSource::Claim) return ::fixy::none;
    return ::fixy::some(spread.of_slot(bench::ThreadSlot{0}).expect("a claim has slot 0"));
}

// The report of one row: warmup calls of body, then one call of body in each
// of the samples, on the measuring core, or with no pin and no claim.
template <class Body>
[[nodiscard]] bench::Report measure_row(RowName const& name, ::fixy::Option<::fixy::CpuIndex> core, std::size_t warmup,
                                        std::size_t samples, Body&& body) {
    bench::Run run{name};
    static_cast<void>(run.batch(1).warmup(warmup).samples(samples));
    for (::fixy::CpuIndex const cpu : core) {
        static_cast<void>(run.core(cpu));
    }
    if (core.is_none()) static_cast<void>(run.no_pin());
    return run.measure(static_cast<Body&&>(body));
}

// The report of a row that times a part of each turn: kWalkSamples calls of sample(), which
// gives the nanoseconds of that part.
template <class Sample>
[[nodiscard]] bench::Report report_own_samples(RowName const& name, Sample const& sample) noexcept {
    ::fixy::HeapArray<double> times = ::fixy::mint_heap_array_with<double>(
        eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<kWalkSamples>(),
        [&sample](std::size_t) noexcept { return static_cast<double>(sample()); });
    return bench::report_of_samples(bench::name_of(name.view()), ::fixy::ElementCount{1}, times);
}

// Prints raw p50 / walk p50 of a walk report, with the p50 of the raw row in
// nanoseconds.
void print_ratio(std::size_t count, ::fixy::TextView kind, double raw_p50, bench::Report const& walk) noexcept {
    double const ratio = walk.pct.p50 > 0 ? raw_p50 / walk.pct.p50 : 0.0;
    bench::print("pool {} workers {} ratio to raw={}\n", count, kind, ::fixy::Fixed<3>{ratio});
}

// The sum of left + right over [first, first + count), in kLanes lanes and
// then in lane order.  It is out of line and has no clone for a constant
// count (noipa), so the raw row, the grain row and each walk run one machine
// code of the kernel, whatever the body that calls it.
[[nodiscard, gnu::noipa]] float sum_run(::fixy::View<float const> left, ::fixy::View<float const> right,
                                        std::size_t first, std::size_t count) noexcept {
    ::fixy::View<float const> const lefts = left.window(first, count).expect("a run of the plane");
    ::fixy::View<float const> const rights = right.window(first, count).expect("a run of the plane");
    ::fixy::FixedArray<float, kLanes> lanes{};
    for (std::size_t base = 0; base < count; base += kLanes) {
        for (::fixy::Index<kLanes> const lane : ::foundation::core::IndexRange<kLanes>{}) {
            float const sum = *lefts.get(base + lane.raw()).expect("a float of the run")
                            + *rights.get(base + lane.raw()).expect("a float of the run");
            lanes.set(lane, lanes.at(lane) + sum);
        }
    }
    float total = 0.0F;
    for (float const lane : lanes) {
        total += lane;
    }
    return total;
}

// A plane of Units floats of one Philox stream.
template <std::size_t Units>
[[nodiscard]] ::fixy::HeapArray<float> plane_of(std::uint64_t seed) noexcept {
    return ::fixy::mint_heap_array_with<float>(
        eff::testing::test().alloc, ::fixy::HeapCount<float>::constant<Units>(), [seed](std::size_t position) noexcept {
            ::fixy::Philox4x32::Counter const block = ::fixy::Philox4x32::generate(position, seed);
            std::uint32_t const word = block.at(::foundation::core::index<0>());
            return static_cast<float>(word >> 8) * 0x1p-24F;
        });
}

// The options of the workers of a pool or of a host: the CPUs of the slots
// [first, end), one for each worker, or the affinity of the process with no
// claim (the cores).
[[nodiscard]] ::fixy::thread::ThreadOptions options_of(bench::Spread const& spread, std::uint32_t first,
                                                       std::size_t end) noexcept {
    if (spread.source() != bench::SpreadSource::Claim || first >= end) return ::fixy::thread::ThreadOptions{};
    ::fixy::AffinityMask mask{};
    for (std::uint32_t slot = first; slot < end; ++slot) {
        ::fixy::CpuIndex const cpu = spread.of_slot(bench::ThreadSlot{slot}).expect("a slot of the claim");
        mask = ::fixy::AffinityLattice::join(
            mask, ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a claim has a mask"));
    }
    return ::fixy::thread::ThreadOptions{.affinity = mask, .placement = ::fixy::thread::ThreadPlacement::OneCpuEach};
}

// The flat plan of count workers: one group of one node, with the CPUs of the
// options.
[[nodiscard]] cc::WorkerPlan<kMostWorkers> flat_plan(std::size_t count) noexcept {
    return cc::WorkerPlan<kMostWorkers>::flat(
        cc::WorkerCount{::fixy::narrow<std::uint32_t>(count).expect("a count of at most kMostWorkers")});
}

// The error of a grain of the can fail row, which no grain gives.
enum class PastBound : std::uint8_t {
    by_a_grain,
};

// The reports of one count of workers.
struct CountRows {
    bench::Report empty{};
    bench::Report walk{};
    bench::Report start{};
    // The can fail row of a pool.  The rows of a host have none.
    ::fixy::Option<bench::Report> can_fail{};
    // The few row, the join row and the join idle row, for a count of 4 or more.
    ::fixy::Option<bench::Report> few{};
    ::fixy::Option<bench::Report> join{};
    ::fixy::Option<bench::Report> idle_join{};
};

// The start of the first grain of one walk of the caller.  Each grain reads the clock and
// sums its run, and the reduce gives the least time.
template <class Caller>
[[nodiscard]] std::uint64_t start_walk(Caller& caller, ::fixy::View<float const> left,
                                       ::fixy::View<float const> right) noexcept {
    cc::TaskScope const scope{};
    auto const map = [left, right](::foundation::core::GrainId grain) noexcept {
        std::uint64_t const now = bench::detail::read_monotonic_ns();
        bench::do_not_optimize(sum_run(left, right, grain.raw() * kGrain, kGrain));
        return now;
    };
    auto const combine = [](std::uint64_t first, std::uint64_t second) noexcept { return ::fixy::min(first, second); };
    return caller
        .template reduce_grains<kWalkGrains>(scope, ::foundation::core::GrainPlan<kGrain>{::fixy::ElementCount{kUnits}},
                                             map, combine)
        .expect("a walk with no cancel ends")
        .expect("a walk has grains");
}

// The report of a first map row: each walk, timed from its start to the least time of its
// maps, which walk gives.
template <class Walk>
[[nodiscard]] bench::Report report_starts(RowName const& name, Walk const& walk) noexcept {
    return report_own_samples(name, [&walk]() noexcept {
        std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
        return walk() - started_ns;
    });
}

// The two planes of a walk, which the halves of a join borrow.
struct WalkPlanes {
    ::fixy::View<float const> left;
    ::fixy::View<float const> right;
};

// The tree of joins of a join row over the grains [first, first + count).  A
// leaf sums one grain.
void join_grains(Worker& worker, WalkPlanes const& planes, std::size_t first, std::size_t count) noexcept {
    if (count == 1) {
        bench::do_not_optimize(sum_run(planes.left, planes.right, first * kGrain, kGrain));
        return;
    }
    std::size_t const half = count / 2;
    worker.join(
        [&planes, first, half](Worker& near) noexcept { join_grains(near, planes, first, half); },
        [&planes, first, half, count](Worker& far) noexcept { join_grains(far, planes, first + half, count - half); });
}

// The report of the row join idle: each tree of joins after a spin of the
// caller of kIdleNanos, with no time of the spin in the sample.
[[nodiscard]] bench::Report report_idle_joins(RowName const& name, Worker& caller, WalkPlanes const& planes) noexcept {
    return report_own_samples(name, [&caller, &planes]() noexcept {
        std::uint64_t const idle_end = bench::detail::read_monotonic_ns() + kIdleNanos;
        while (bench::detail::read_monotonic_ns() < idle_end)
            CRUCIBLE_SPIN_PAUSE;
        std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
        join_grains(caller, planes, 0, kWalkGrains);
        return bench::detail::read_monotonic_ns() - started_ns;
    });
}

[[nodiscard]] CountRows run_rows(std::size_t count, bench::Spread const& spread, ::fixy::View<float const> left,
                                 ::fixy::View<float const> right) noexcept {
    ::fixy::Option<::fixy::CpuIndex> const core = measuring_core_of(spread);
    return cc::run_worker_pool<kMostWorkers>(
               PoolCtx{eff::testing::bg()}, options_of(spread, 1, count), flat_plan(count),
               [count, core, left, right](Worker& caller) noexcept {
                   CountRows rows{};
                   cc::TaskScope scope{};
                   auto const empty = [](Worker& /*worker*/, ::foundation::core::GrainId /*grain*/) noexcept {};
                   rows.empty = measure_row(
                       row_name(count, "empty"), core, kEmptyWarmup, kEmptySamples,
                       [&caller, &scope, &empty]() noexcept {
                           static_cast<void>(caller.for_each_grain(
                               scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kEmptyGrains}}, empty));
                       });
                   std::size_t bound = kEmptyGrains;
                   bench::do_not_optimize(bound);
                   auto const can_fail = [bound](Worker& /*worker*/, ::foundation::core::GrainId grain) noexcept
                       -> ::fixy::Result<::foundation::core::Unit, PastBound> {
                       if (grain.raw() >= bound) return ::fixy::err(PastBound::by_a_grain);
                       return ::foundation::core::Unit{};
                   };
                   rows.can_fail = ::fixy::some(measure_row(
                       row_name(count, "can fail"), core, kEmptyWarmup, kEmptySamples,
                       [&caller, &scope, &can_fail]() noexcept {
                           bench::do_not_optimize(
                               caller
                                   .for_each_grain(scope,
                                                   ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kEmptyGrains}},
                                                   can_fail)
                                   .is_ok());
                       }));
                   if (count >= 4) {
                       auto const span = [](Worker& /*worker*/, cc::GrainSpan /*grains*/) noexcept {};
                       rows.few = ::fixy::some(
                           measure_row(row_name(count, "few"), core, kEmptyWarmup, kEmptySamples,
                                       [&caller, &scope, &span]() noexcept {
                                           static_cast<void>(caller.for_each_waiting_span(
                                               kTestRunner, "the row states the ranges of the call itself", scope,
                                               ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kEmptyGrains}},
                                               kFewRanges, span));
                                       }));
                   }
                   auto const map = [left, right](::foundation::core::GrainId grain) noexcept {
                       return sum_run(left, right, grain.raw() * kGrain, kGrain);
                   };
                   auto const combine = [](float first, float second) noexcept { return first + second; };
                   float sum = 0.0F;
                   auto const walk = [&caller, &scope, &map, &combine, &sum]() noexcept {
                       sum = caller
                                 .reduce_grains<kWalkGrains>(
                                     scope, ::foundation::core::GrainPlan<kGrain>{::fixy::ElementCount{kUnits}}, map,
                                     combine)
                                 .expect("a walk with no cancel ends")
                                 .expect("a walk has grains");
                   };
                   rows.walk = measure_row(row_name(count, "reduce"), core, kWalkWarmup, kWalkSamples, walk);
                   rows.start = report_starts(row_name(count, "first map"), [&caller, left, right]() noexcept {
                       return start_walk(caller, left, right);
                   });
                   bench::do_not_optimize(sum);
                   if (count >= 4) {
                       WalkPlanes const planes{.left = left, .right = right};
                       rows.join = ::fixy::some(
                           measure_row(row_name(count, "join"), core, kWalkWarmup, kWalkSamples,
                                       [&caller, &planes]() noexcept { join_grains(caller, planes, 0, kWalkGrains); }));
                       rows.idle_join = ::fixy::some(report_idle_joins(row_name(count, "join idle"), caller, planes));
                   }
                   return rows;
               })
        .expect("the bench starts the workers of the pool");
}

// The rows of a host of count - 1 seats and the caller (one host for each
// count): each sample is one run of the caller.
[[nodiscard]] CountRows run_host_rows(std::size_t count, bench::Spread const& spread, ::fixy::View<float const> left,
                                      ::fixy::View<float const> right) noexcept {
    PoolCtx const ctx{eff::testing::bg()};
    ::fixy::Option<::fixy::CpuIndex> const core = measuring_core_of(spread);
    ::fixy::Box<Host> const host =
        cc::mint_pool_host<kHostSeats, 1>(
            ctx, options_of(spread, 1, count),
            cc::WorkerPlan<kHostSeats>::flat(
                cc::WorkerCount{::fixy::narrow<std::uint32_t>(count - 1).expect("a count of at most kHostSeats")}))
            .expect("the bench starts each seat of the host");
    CountRows rows{};
    auto const empty = [](Visitor& /*worker*/, ::foundation::core::GrainId /*grain*/) noexcept {};
    rows.empty =
        measure_row(row_name(count, "host empty"), core, kEmptyWarmup, kEmptySamples, [&host, &ctx, &empty]() noexcept {
            bool const has_ended = host->run(ctx, [&empty](Visitor& caller) noexcept {
                cc::TaskScope scope{};
                return caller
                    .for_each_grain(scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kEmptyGrains}}, empty)
                    .is_ok();
            });
            bench::do_not_optimize(has_ended);
        });
    auto const map = [left, right](::foundation::core::GrainId grain) noexcept {
        return sum_run(left, right, grain.raw() * kGrain, kGrain);
    };
    float sum = 0.0F;
    auto const walk = [&host, &ctx, &map, &sum]() noexcept {
        sum = host->run(ctx, [&map](Visitor& caller) noexcept {
            cc::TaskScope scope{};
            return caller
                .reduce_grains<kWalkGrains>(scope, ::foundation::core::GrainPlan<kGrain>{::fixy::ElementCount{kUnits}},
                                            map, [](float first, float second) noexcept { return first + second; })
                .expect("a walk with no cancel ends")
                .expect("a walk has grains");
        });
    };
    rows.walk = measure_row(row_name(count, "host reduce"), core, kWalkWarmup, kWalkSamples, walk);
    rows.start = report_starts(row_name(count, "host first map"), [&host, &ctx, left, right]() noexcept {
        return host->run(ctx, [left, right](Visitor& caller) noexcept { return start_walk(caller, left, right); });
    });
    bench::do_not_optimize(sum);
    return rows;
}

// The first core of the claim that shares no L3 cache with the core of slot 0, or none.
[[nodiscard]] ::fixy::Option<::fixy::CpuIndex> far_core_of(bench::Spread const& spread) noexcept {
    ::fixy::AffinityMask const group =
        bench::read_l3_group(spread.of_slot(bench::ThreadSlot{0}).expect("a claim has slot 0"));
    if (group.is_empty()) return ::fixy::none;
    for (std::uint32_t slot = 1; slot < spread.count(); ++slot) {
        ::fixy::CpuIndex const cpu = spread.of_slot(bench::ThreadSlot{slot}).expect("a slot of the claim");
        if (!group.holds(cpu)) return ::fixy::some(cpu);
    }
    return ::fixy::none;
}

// The far start row, with worker 1 on the far core.  The caller owns the first half of the
// grains, and worker 1 the second one.  A grain takes some microseconds, so the caller ends
// its half long after worker 1 started its own.
[[nodiscard]] bench::Report run_far_start(::fixy::CpuIndex far, ::fixy::View<float const> left,
                                          ::fixy::View<float const> right) noexcept {
    ::fixy::thread::ThreadOptions const options{
        .affinity = ::foundation::algebra::lattices::mask_of_cpu(far).expect("a CPU of a claim has a mask"),
        .placement = ::fixy::thread::ThreadPlacement::OneCpuEach};
    return cc::run_worker_pool<kMostWorkers>(
               PoolCtx{eff::testing::bg()}, options, flat_plan(2),
               [left, right](Worker& caller) noexcept {
                   auto const map = [left, right](::foundation::core::GrainId grain) noexcept {
                       std::uint64_t const now = bench::detail::read_monotonic_ns();
                       bench::do_not_optimize(sum_run(left, right, grain.raw() * kGrain, kGrain));
                       return grain.raw() < kWalkGrains / 2 ? ~std::uint64_t{0} : now;
                   };
                   auto const earlier = [](std::uint64_t first, std::uint64_t second) noexcept {
                       return ::fixy::min(first, second);
                   };
                   return report_starts(row_name(2, "far start"), [&caller, &map, &earlier]() noexcept {
                       cc::TaskScope const scope{};
                       return caller
                           .reduce_grains<kWalkGrains>(
                               scope, ::foundation::core::GrainPlan<kGrain>{::fixy::ElementCount{kUnits}}, map, earlier)
                           .expect("a walk with no cancel ends")
                           .expect("a walk has grains");
                   });
               })
        .expect("the bench starts the worker of the far core");
}

// The row of a pool with more workers than cores: 8 workers on the cores of the first 4
// slots.  Each of the 7 started workers takes one core, because no load balancer moves a
// thread between the isolated cores of a claim.
[[nodiscard]] bench::Report run_shared_cores(bench::Spread const& spread, ::fixy::View<float const> left,
                                             ::fixy::View<float const> right) noexcept {
    return cc::run_worker_pool<kMostWorkers>(
               PoolCtx{eff::testing::bg()}, options_of(spread, 0, 4), flat_plan(8),
               [left, right](Worker& caller) noexcept {
                   cc::TaskScope const scope{};
                   auto const map = [left, right](::foundation::core::GrainId grain) noexcept {
                       return sum_run(left, right, grain.raw() * kGrain, kGrain);
                   };
                   auto const combine = [](float first, float second) noexcept { return first + second; };
                   return report_own_samples(
                       row_name(8, "on 4 cores reduce"), [&caller, &scope, &map, &combine]() noexcept {
                           std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
                           bench::do_not_optimize(
                               caller
                                   .reduce_grains<kWalkGrains>(
                                       scope, ::foundation::core::GrainPlan<kGrain>{::fixy::ElementCount{kUnits}}, map,
                                       combine)
                                   .is_ok());
                           return bench::detail::read_monotonic_ns() - started_ns;
                       });
               })
        .expect("the bench starts the workers of the shared cores");
}

// One run of a caller on the host: a call of 3 ranges over the first 12 grains
// of its planes.
void run_caller(CallerHost const& host, ::fixy::View<float const> left, ::fixy::View<float const> right) noexcept {
    auto const span = [left, right](HostCaller& /*worker*/, cc::GrainSpan grains) noexcept {
        for (std::size_t grain = grains.first().raw(); grain < grains.end().raw(); ++grain) {
            bench::do_not_optimize(sum_run(left, right, grain * kGrain, kGrain));
        }
    };
    bool const has_ended = host.run(PoolCtx{eff::testing::bg()}, [&span](HostCaller& visitor) noexcept {
        cc::TaskScope scope{};
        return visitor
            .for_each_waiting_span(kTestRunner, "the row states the ranges of the call itself", scope,
                                   ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kCallerGrains}}, kFewRanges,
                                   span)
            .is_ok();
    });
    bench::do_not_optimize(has_ended);
}

// The rows of the callers on a host whose seats take the slots after those of
// the callers, at most kHostSeats of them.  Caller 0 is the measuring thread.
// Each other caller has planes of its own.
void add_caller_rows(::fixy::FixedList<bench::Report, kReports>& reports, bench::Spread const& spread,
                     ::fixy::View<float const> left, ::fixy::View<float const> right) noexcept {
    PoolCtx const ctx{eff::testing::bg()};
    ::fixy::Option<::fixy::CpuIndex> const core = measuring_core_of(spread);
    std::size_t const seats = ::fixy::min(kHostSeats, spread.count() - kCallers);
    ::fixy::Box<CallerHost> const host =
        cc::mint_pool_host<kHostSeats, kCallers>(
            ctx, options_of(spread, kCallers, kCallers + seats),
            cc::WorkerPlan<kHostSeats>::flat(
                cc::WorkerCount{::fixy::narrow<std::uint32_t>(seats).expect("a count of at most kHostSeats")}))
            .expect("the bench starts each seat of the host");
    CallerHost const& shared = *host;
    auto const measured = [&shared, left, right]() noexcept { run_caller(shared, left, right); };
    bench::add_report(reports, measure_row(row_name(seats, "callers 1"), core, kEmptyWarmup, kCallerSamples, measured));
    ::fixy::Atomic<bool> is_stopped{false};
    ::fixy::Atomic<std::uint32_t> running{0};
    auto const beside = [&shared, &is_stopped, &running, spread](::fixy::thread::BesideIndex index) noexcept {
        std::uint32_t const caller = index.raw() + 1;
        if (spread.source() == bench::SpreadSource::Claim) {
            bench::pin_calling_thread_to(spread.of_slot(bench::ThreadSlot{caller}).expect("a slot of a caller"))
                .expect("the pin of a caller to its slot");
        }
        ::fixy::HeapArray<float> const own_left = plane_of<kCallerGrains * kGrain>(2 * std::uint64_t{caller} + 13);
        ::fixy::HeapArray<float> const own_right = plane_of<kCallerGrains * kGrain>(2 * std::uint64_t{caller} + 14);
        static_cast<void>(running.fetch_add_acq_rel(1));
        while (!is_stopped.load_acquire())
            run_caller(shared, own_left.view(), own_right.view());
    };
    auto const measure = [&measured, &is_stopped, &running, core, seats]() noexcept {
        while (running.load_acquire() != kCallers - 1)
            CRUCIBLE_SPIN_PAUSE;
        bench::Report report = measure_row(row_name(seats, "callers 4"), core, kEmptyWarmup, kCallerSamples, measured);
        is_stopped.store_release(true);
        return report;
    };
    bench::add_report(reports,
                      ::fixy::thread::run_beside_each(
                          ctx, ::fixy::thread::ThreadOptions{},
                          ::fixy::thread::BesideCount<kCallers - 1>::check(kCallers - 1).expect("the other callers"),
                          beside, measure)
                          .expect("the bench starts the other callers"));
}

}  // namespace

int main() {
    bench::JsonTail const json = bench::env_json();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    if (spread.source() != bench::SpreadSource::Claim) {
        bench::print("  no claimed core: other work can use the CPUs of the workers, so each row is noisy\n");
    } else {
        bench::pin_calling_thread_to(spread.of_slot(bench::ThreadSlot{0}).expect("a claim has slot 0"))
            .expect("the pin of the main thread to slot 0");
    }
    ::fixy::Option<::fixy::CpuIndex> const core = measuring_core_of(spread);
    ::fixy::HeapArray<float> const left = plane_of<kUnits>(11);
    ::fixy::HeapArray<float> const right = plane_of<kUnits>(13);
    ::fixy::FixedList<bench::Report, kReports> reports{};
    float raw_sum = 0.0F;
    bench::Report raw =
        measure_row(row_name(1, "raw"), core, kWalkWarmup, kWalkSamples,
                    [&left, &right, &raw_sum]() noexcept { raw_sum = sum_run(left.view(), right.view(), 0, kUnits); });
    bench::do_not_optimize(raw_sum);
    double const raw_p50 = raw.pct.p50;
    bench::add_report(reports, std::move(raw));
    float grain_sum = 0.0F;
    bench::add_report(reports, measure_row(row_name(1, "grain"), core, kWalkWarmup, kWalkSamples,
                                           [&left, &right, &grain_sum]() noexcept {
                                               float sum = 0.0F;
                                               for (std::size_t grain = 0; grain < kWalkGrains; ++grain) {
                                                   sum += sum_run(left.view(), right.view(), grain * kGrain, kGrain);
                                               }
                                               grain_sum = sum;
                                           }));
    bench::do_not_optimize(grain_sum);
    std::size_t const slots = spread.count();
    for (std::size_t const count : ::fixy::FixedArray<std::size_t, 4>{1u, 2u, 4u, 8u}) {
        if (count > slots) break;
        CountRows rows = run_rows(count, spread, left.view(), right.view());
        print_ratio(count, "reduce", raw_p50, rows.walk);
        auto const add = [&reports](bench::Report row) noexcept { bench::add_report(reports, std::move(row)); };
        auto const skip = []() noexcept {};
        bench::add_report(reports, std::move(rows.empty));
        std::move(rows.can_fail).match(add, skip);
        std::move(rows.few).match(add, skip);
        bench::add_report(reports, std::move(rows.walk));
        bench::add_report(reports, std::move(rows.start));
        std::move(rows.join).match(add, skip);
        std::move(rows.idle_join).match(add, skip);
    }
    for (std::size_t const count : ::fixy::FixedArray<std::size_t, 3>{2u, 4u, 8u}) {
        if (count > slots || count - 1 > kHostSeats) break;
        CountRows rows = run_host_rows(count, spread, left.view(), right.view());
        print_ratio(count, "host reduce", raw_p50, rows.walk);
        bench::add_report(reports, std::move(rows.empty));
        bench::add_report(reports, std::move(rows.walk));
        bench::add_report(reports, std::move(rows.start));
    }
    if (core.is_some() && slots >= 4) {
        far_core_of(spread).match(
            [&reports, &left, &right](::fixy::CpuIndex far) noexcept {
                bench::add_report(reports, run_far_start(far, left.view(), right.view()));
            },
            []() noexcept { bench::print("no core of the claim has another L3 cache: no row far start\n"); });
        bench::add_report(reports, run_shared_cores(spread, left.view(), right.view()));
    }
    if (slots > kCallers) add_caller_rows(reports, spread, left.view(), right.view());
    bench::emit_reports(reports.view(), json);
    return 0;
}
