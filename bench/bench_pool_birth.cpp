// The birth of a thread and of a pool of fixy/concurrent/WorkerPool.h on a core that shares
// no L3 cache with the core of the caller.
//
// Rows
//   thread birth  the time from the call of the thread door (run_joined of
//                 fixy/os/ThreadTasks.h) to the first act of the body of its thread
//   pool birth    the time from the call that makes a pool of 2 workers to the first grain
//                 of worker 1.  So it holds the birth of a thread, the set-up of the pool
//                 and the start of the first call
//   first pool birth
//                 the same time for the first pool of the process, so the row has one
//                 sample.  That pool also starts the first thread of the process, takes the
//                 first block of the heap, and reads the CPU limit
//   Each other sample makes a new thread or a new pool and ends it.  utils/known-gaps.txt
//   has the time of a bare thread of the C library beside the pool birth, and the time of a
//   pool with a known price of a wake beside the first pool birth.
//
// First walks
//   The first walks of a pool of the program can start before its workers ran, so they wait
//   for the rest of this birth.  Each later walk finds the workers awake or parked, and
//   bench_worker_pool gives its time.
//
// Cores
//   The caller runs on the core of slot 0, and the thread on the first core of the claim with
//   another L3 cache.  A claim of 9 cores spans two groups on a host whose groups have 8
//   cores.  With no claim or no such core, the bench gives no row.
//
// Command
//       python3 utils/bin/loop bench --cores 9 bench_pool_birth

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Atomic.h>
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
[[nodiscard]] constexpr PoolCtx grant_pool() noexcept { return PoolCtx{eff::testing::bg()}; }

using Worker = cc::PoolWorker<2, 0>;

constexpr std::size_t kBirths = 1000;

// The grain of the caller takes 2 milliseconds, so worker 1 starts the other one.
constexpr std::uint64_t kCallerGrainNanos = 2000000;

// The first core of the claim that shares no L3 cache with the core of slot 0, or none.
[[nodiscard]] ::fixy::Option<::fixy::CpuIndex> far_core_of(bench::Spread const& spread) noexcept {
    if (spread.source() != bench::SpreadSource::Claim) return ::fixy::none;
    ::fixy::AffinityMask const group =
        bench::read_l3_group(spread.of_slot(bench::ThreadSlot{0}).expect("a claim has slot 0"));
    if (group.is_empty()) return ::fixy::none;
    for (std::uint32_t slot = 1; slot < spread.count(); ++slot) {
        ::fixy::CpuIndex const cpu = spread.of_slot(bench::ThreadSlot{slot}).expect("a slot of the claim");
        if (!group.holds(cpu)) return ::fixy::some(cpu);
    }
    return ::fixy::none;
}

// The options of one thread on the far core.
[[nodiscard]] ::fixy::thread::ThreadOptions options_on(::fixy::CpuIndex far) noexcept {
    return ::fixy::thread::ThreadOptions{
        .affinity = ::foundation::algebra::lattices::mask_of_cpu(far).expect("a CPU of a claim has a mask"),
        .placement = ::fixy::thread::ThreadPlacement::OneCpuEach};
}

// The report of Births calls of birth(), which gives the time of the first act of the thread
// that it made.
template <std::size_t Births, class Birth>
[[nodiscard]] bench::Report report_births(::fixy::TextView name, Birth const& birth) noexcept {
    ::fixy::HeapArray<double> times = ::fixy::mint_heap_array_with<double>(
        eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<Births>(), [&birth](std::size_t) noexcept {
            std::uint64_t const began_ns = bench::detail::read_monotonic_ns();
            return static_cast<double>(birth() - began_ns);
        });
    return bench::report_of_samples(bench::name_of(name), ::fixy::ElementCount{1}, times);
}

// The time of the first act of a new thread on the far core.
[[nodiscard]] std::uint64_t start_a_thread(::fixy::CpuIndex far) noexcept {
    ::fixy::Atomic<std::uint64_t> first_ns{0};
    ::fixy::thread::run_joined(grant_pool(), options_on(far), [&first_ns]() noexcept {
        first_ns.store_release(bench::detail::read_monotonic_ns());
    }).expect("the bench starts the thread of the far core");
    return first_ns.load_acquire();
}

// The time of the first grain of worker 1 of a new pool, with worker 1 on the far core.
[[nodiscard]] std::uint64_t start_a_pool(::fixy::CpuIndex far) noexcept {
    return cc::run_worker_pool<2>(
               grant_pool(), options_on(far), cc::WorkerPlan<2>::flat(cc::WorkerCount{std::uint32_t{2}}),
               [](Worker& caller) noexcept {
                   auto const start_of_grain = [](::foundation::core::GrainId grain) noexcept {
                       std::uint64_t const now = bench::detail::read_monotonic_ns();
                       if (grain.raw() == 1) return now;
                       while (bench::detail::read_monotonic_ns() - now < kCallerGrainNanos)
                           CRUCIBLE_SPIN_PAUSE;
                       return ~std::uint64_t{0};
                   };
                   auto const earlier = [](std::uint64_t first, std::uint64_t second) noexcept {
                       return ::fixy::min(first, second);
                   };
                   cc::TaskScope const scope{};
                   return caller
                       .reduce_grains<2>(scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{std::size_t{2}}},
                                         start_of_grain, earlier)
                       .expect("a call with no cancel ends")
                       .expect("a call has grains");
               })
        .expect("the bench starts the worker of the far core");
}

}  // namespace

int main() {
    bench::JsonTail const json = bench::env_json();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    ::fixy::FixedList<bench::Report, 3> reports{};
    far_core_of(spread).match(
        [&reports, &spread](::fixy::CpuIndex far) noexcept {
            bench::pin_calling_thread_to(spread.of_slot(bench::ThreadSlot{0}).expect("a claim has slot 0"))
                .expect("the pin of the main thread to slot 0");
            auto const thread = [far]() noexcept { return start_a_thread(far); };
            auto const pool = [far]() noexcept { return start_a_pool(far); };
            bench::add_report(reports, report_births<1>("first pool birth", pool));
            bench::add_report(reports, report_births<kBirths>("thread birth", thread));
            bench::add_report(reports, report_births<kBirths>("pool birth", pool));
        },
        []() noexcept { bench::print("  no claimed core has another L3 cache: no row\n"); });
    bench::emit_reports(reports.view(), json);
    return 0;
}
