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
//   walk       a reduce over the grains of two planes of 1024 x 1024 floats,
//              8 MiB in the L3 cache of one group: each grain of 16384 floats
//              sums left + right in 8 lanes, and the tree of the grains gives
//              the result.  The pool of this bench has no door that splits a
//              region to write, so the walk reads its two planes and writes
//              no third one
//   start      the time from the start of a walk to the start of its first
//              grain: the posts and the wakes before the first member runs
//   raw        the same sum as one loop on the measuring core, the reference
//              of the walk
//   grain      the sum of each grain in a plain loop on the measuring core,
//              so a gap between raw and walk at 1 worker shows in the kernel
//              of a grain or in the pool
//   host empty, host walk, host start
//              the empty loop and the walk, each in one host.run of the
//              caller on a host of count - 1 seats
//   Each line gives the p50, the p99 and the most time of the samples in
//   nanoseconds.  A walk line also gives raw p50 / walk p50: 1.0 or more is a
//   walk at least as fast as one core.
//
// Cores
//   The main thread is worker 0 on the CPU of slot 0 of the spread of the run.
//   The other workers start with the placement OneCpuEach over the CPUs of
//   slots 1 to N - 1, so each worker has a core of its own.  The pools and the
//   hosts take flat plans, whose workers have no CPU, so a seat of a host
//   takes the CPU of its index in that mask (seat_options of PoolHost.h), and
//   seat k runs on slot k + 1.  With no claim, the workers keep the affinity
//   of the process, and the bench marks its rows as noisy.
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

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;

// A context that runs a pool.
using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

constexpr std::size_t kMostWorkers = 64;
using Worker = cc::PoolWorker<kMostWorkers, 0>;
constexpr std::size_t kHostSeats = 8;
using Host = cc::PoolHost<kHostSeats, 1>;
using Visitor = cc::PoolWorker<kHostSeats, 1>;

constexpr std::size_t kSide = 1024;
constexpr std::size_t kUnits = kSide * kSide;
constexpr std::size_t kGrain = 16384;
constexpr std::size_t kWalkGrains = kUnits / kGrain;
constexpr std::size_t kEmptyGrains = 1024;
constexpr std::size_t kEmptySamples = 2000;
constexpr std::size_t kWalkSamples = 200;
constexpr std::size_t kLanes = 8;

using Samples = ::fixy::FixedList<std::uint64_t, kEmptySamples>;

// The value of rank in the samples (as in bench_sleep_roster).  Complexity:
// O(n^2) for the n samples.
[[nodiscard]] std::uint64_t value_of_rank(::fixy::View<std::uint64_t const> samples, std::size_t rank) noexcept {
    for (std::uint64_t const value : samples) {
        std::size_t below = 0;
        std::size_t at_or_below = 0;
        for (std::uint64_t const other : samples) {
            below += other < value ? 1 : 0;
            at_or_below += other <= value ? 1 : 0;
        }
        if (below <= rank && at_or_below > rank) return value;
    }
    return 0;
}

[[nodiscard]] std::uint64_t median_of(Samples const& samples) noexcept {
    return value_of_rank(samples.view(), samples.size() / 2);
}

void print_row(::fixy::TextView name, std::uint64_t workers, Samples const& samples) noexcept {
    ::fixy::View<std::uint64_t const> const view = samples.view();
    std::size_t const size = view.size();
    bench::print("pool {} workers {}  p50={} ns  p99={} ns  max={} ns\n", workers, name, value_of_rank(view, size / 2),
                 value_of_rank(view, size * 99 / 100), value_of_rank(view, size - 1));
}

// The sum of left + right over [first, first + count), in kLanes lanes and
// then in lane order.
[[nodiscard]] float sum_run(::fixy::View<float const> left, ::fixy::View<float const> right, std::size_t first,
                            std::size_t count) noexcept {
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

// A plane of floats of one Philox stream.
[[nodiscard]] ::fixy::HeapArray<float> plane_of(std::uint64_t seed) noexcept {
    return ::fixy::mint_heap_array_with<float>(
        eff::testing::test().alloc, ::fixy::ElementCount{kUnits}, [seed](std::size_t position) noexcept {
            ::fixy::Philox4x32::Counter const block = ::fixy::Philox4x32::generate(position, seed);
            std::uint32_t const word = block.at(::foundation::core::index<0>());
            return static_cast<float>(word >> 8) * 0x1p-24F;
        });
}

// The options of the workers of a pool of count workers: the CPUs of slots 1
// to count - 1, one for each worker, or the affinity of the process with no
// claim (the cores).
[[nodiscard]] ::fixy::thread::ThreadOptions options_of(bench::Spread const& spread, std::size_t count) noexcept {
    if (spread.source() != bench::SpreadSource::Claim || count < 2) return ::fixy::thread::ThreadOptions{};
    ::fixy::AffinityMask mask{};
    for (std::uint32_t slot = 1; slot < count; ++slot) {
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

// The rows of one count of workers.
struct PoolRows {
    Samples empty{};
    Samples walk{};
    Samples start{};
    float sum = 0.0F;
};

// The start of each grain of one walk.  Each grain stores its own element
// with release order, on the thread that runs it, and the caller loads them
// after the end of the call.
using GrainStarts = ::fixy::FixedArray<::fixy::Atomic<std::uint64_t>, kWalkGrains>;

// Stores the start of the grain.
void mark_start(GrainStarts& starts, ::foundation::core::GrainId grain) noexcept {
    std::uint64_t const now = bench::detail::read_monotonic_ns();
    starts.with_element(::fixy::Index<kWalkGrains>::check(grain.raw()).expect("a grain of the walk"),
                        [now](::fixy::Atomic<std::uint64_t>& start) noexcept { start.store_release(now); });
}

// The start of the first grain of a walk.
[[nodiscard]] std::uint64_t first_start_of(GrainStarts const& starts) noexcept {
    std::uint64_t first = ~std::uint64_t{0};
    for (::fixy::Atomic<std::uint64_t> const& start : starts.view()) {
        first = ::fixy::min(first, start.load_acquire());
    }
    return first;
}

[[nodiscard]] PoolRows run_rows(std::size_t count, bench::Spread const& spread, ::fixy::View<float const> left,
                                ::fixy::View<float const> right) noexcept {
    return cc::run_worker_pool<kMostWorkers>(
               PoolCtx{eff::testing::bg()}, options_of(spread, count), flat_plan(count),
               [left, right](Worker& caller) noexcept {
                   PoolRows rows{};
                   cc::TaskScope scope{};
                   auto const empty = [](Worker& /*worker*/, ::foundation::core::GrainId /*grain*/) noexcept {};
                   for (std::size_t sample = 0; sample < kEmptySamples; ++sample) {
                       std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
                       static_cast<void>(caller.for_each_grain(
                           scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kEmptyGrains}}, empty));
                       std::uint64_t const ended_ns = bench::detail::read_monotonic_ns();
                       static_cast<void>(rows.empty.append(ended_ns - started_ns).expect("a row of samples"));
                   }
                   GrainStarts starts{};
                   auto const map = [left, right, &starts](::foundation::core::GrainId grain) noexcept {
                       mark_start(starts, grain);
                       return sum_run(left, right, grain.raw() * kGrain, kGrain);
                   };
                   auto const combine = [](float first, float second) noexcept { return first + second; };
                   for (std::size_t sample = 0; sample < kWalkSamples; ++sample) {
                       std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
                       float const sum =
                           caller
                               .reduce_grains<kWalkGrains>(
                                   scope, ::foundation::core::GrainPlan<kGrain>{::fixy::ElementCount{kUnits}}, map,
                                   combine)
                               .expect("a walk with no cancel ends")
                               .expect("a walk has grains");
                       std::uint64_t const ended_ns = bench::detail::read_monotonic_ns();
                       rows.sum = sum;
                       static_cast<void>(rows.walk.append(ended_ns - started_ns).expect("a row of samples"));
                       static_cast<void>(
                           rows.start.append(first_start_of(starts) - started_ns).expect("a row of samples"));
                   }
                   return rows;
               })
        .expect("the bench starts the workers of the pool");
}

// The rows of a host of count - 1 seats and the caller (one host for each
// count): each sample is one run of the caller.
[[nodiscard]] PoolRows run_host_rows(std::size_t count, bench::Spread const& spread, ::fixy::View<float const> left,
                                     ::fixy::View<float const> right) noexcept {
    PoolCtx const ctx{eff::testing::bg()};
    ::fixy::Box<Host> const host =
        cc::mint_pool_host<kHostSeats, 1>(
            ctx, options_of(spread, count),
            cc::WorkerPlan<kHostSeats>::flat(
                cc::WorkerCount{::fixy::narrow<std::uint32_t>(count - 1).expect("a count of at most kHostSeats")}))
            .expect("the bench starts each seat of the host");
    PoolRows rows{};
    auto const empty = [](Visitor& /*worker*/, ::foundation::core::GrainId /*grain*/) noexcept {};
    for (std::size_t sample = 0; sample < kEmptySamples; ++sample) {
        std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
        bool const has_ended = host->run(ctx, [&empty](Visitor& caller) noexcept {
            cc::TaskScope scope{};
            return caller
                .for_each_grain(scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kEmptyGrains}}, empty)
                .is_ok();
        });
        std::uint64_t const ended_ns = bench::detail::read_monotonic_ns();
        bench::do_not_optimize(has_ended);
        static_cast<void>(rows.empty.append(ended_ns - started_ns).expect("a row of samples"));
    }
    GrainStarts starts{};
    auto const map = [left, right, &starts](::foundation::core::GrainId grain) noexcept {
        mark_start(starts, grain);
        return sum_run(left, right, grain.raw() * kGrain, kGrain);
    };
    for (std::size_t sample = 0; sample < kWalkSamples; ++sample) {
        std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
        float const sum = host->run(ctx, [&map](Visitor& caller) noexcept {
            cc::TaskScope scope{};
            return caller
                .reduce_grains<kWalkGrains>(scope, ::foundation::core::GrainPlan<kGrain>{::fixy::ElementCount{kUnits}},
                                            map, [](float first, float second) noexcept { return first + second; })
                .expect("a walk with no cancel ends")
                .expect("a walk has grains");
        });
        std::uint64_t const ended_ns = bench::detail::read_monotonic_ns();
        rows.sum = sum;
        static_cast<void>(rows.walk.append(ended_ns - started_ns).expect("a row of samples"));
        static_cast<void>(rows.start.append(first_start_of(starts) - started_ns).expect("a row of samples"));
    }
    return rows;
}

}  // namespace

int main() {
    bench::Spread const spread = bench::Spread::of_calling_thread();
    if (spread.source() != bench::SpreadSource::Claim) {
        bench::print("  no claimed core: other work can use the CPUs of the workers, so each row is noisy\n");
    } else {
        bench::pin_calling_thread_to(spread.of_slot(bench::ThreadSlot{0}).expect("a claim has slot 0"))
            .expect("the pin of the main thread to slot 0");
    }
    ::fixy::HeapArray<float> const left = plane_of(11);
    ::fixy::HeapArray<float> const right = plane_of(13);
    Samples raw{};
    float raw_sum = 0.0F;
    for (std::size_t sample = 0; sample < kWalkSamples; ++sample) {
        std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
        raw_sum = sum_run(left.view(), right.view(), 0, kUnits);
        std::uint64_t const ended_ns = bench::detail::read_monotonic_ns();
        static_cast<void>(raw.append(ended_ns - started_ns).expect("a row of samples"));
    }
    bench::do_not_optimize(raw_sum);
    print_row("raw  ", 1, raw);
    Samples grains{};
    for (std::size_t sample = 0; sample < kWalkSamples; ++sample) {
        std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
        float sum = 0.0F;
        for (std::size_t grain = 0; grain < kWalkGrains; ++grain) {
            sum += sum_run(left.view(), right.view(), grain * kGrain, kGrain);
        }
        std::uint64_t const ended_ns = bench::detail::read_monotonic_ns();
        bench::do_not_optimize(sum);
        static_cast<void>(grains.append(ended_ns - started_ns).expect("a row of samples"));
    }
    print_row("grain", 1, grains);
    std::uint64_t const raw_median = median_of(raw);
    std::size_t const slots = spread.count();
    for (std::size_t const count : ::fixy::FixedArray<std::size_t, 4>{1u, 2u, 4u, 8u}) {
        if (count > slots) break;
        PoolRows const rows = run_rows(count, spread, left.view(), right.view());
        bench::do_not_optimize(rows.sum);
        print_row("empty", count, rows.empty);
        print_row("walk ", count, rows.walk);
        print_row("start", count, rows.start);
        std::uint64_t const walk_median = median_of(rows.walk);
        bench::print("pool {} workers walk ratio to raw={} permille\n", std::uint64_t{count},
                     walk_median == 0 ? std::uint64_t{0} : raw_median * 1000 / walk_median);
    }
    for (std::size_t const count : ::fixy::FixedArray<std::size_t, 3>{2u, 4u, 8u}) {
        if (count > slots || count - 1 > kHostSeats) break;
        PoolRows const rows = run_host_rows(count, spread, left.view(), right.view());
        bench::do_not_optimize(rows.sum);
        print_row("host empty", count, rows.empty);
        print_row("host walk ", count, rows.walk);
        print_row("host start", count, rows.start);
        std::uint64_t const walk_median = median_of(rows.walk);
        bench::print("pool {} workers host walk ratio to raw={} permille\n", std::uint64_t{count},
                     walk_median == 0 ? std::uint64_t{0} : raw_median * 1000 / walk_median);
    }
    return 0;
}
