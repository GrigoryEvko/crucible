// Bench of the record path beside a busy pool, with and without the claim of
// the spin core.
//
// Rows
//   Each row times try_append of a TraceRing on the main thread, the
//   producer of the record path, pinned to the CPU of slot 0 of the run.
//     quiet     no other thread runs
//     shared    one busy thread on each CPU of the run, the CPU of the
//               producer too, as a pool that takes each core of the process
//     claimed   the producer claims its core in a table of claimed CPUs, and
//               the busy threads take one CPU of each core that holds no
//               claimed CPU, as claim_pool_cores of
//               fixy/concurrent/WorkerPlan.h does, so they keep off that core
//   A busy thread spins on arithmetic until the row ends.  Each line gives the
//   percentiles of the time of one append.  The rows quiet and claimed are
//   reports of the harness for loop bench.  The row shared is a line of text:
//   its busy thread takes the CPU of the producer, and that loss is what the
//   row measures, so no window of it is clean, and no number of it is of
//   record.
//
// Commands
//   On a claim of the cores of the run, so the rows of the busy threads share
//   no core with other work:
//       python3 utils/bin/loop bench --cores 6 bench_spin_isolation
//   A run on two cores has one busy thread in the claimed row.

#include <crucible/TraceRing.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/StageCpus.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Topology.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

#include "bench_harness.h"
#include "../test/trace_rig.h"

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;

using RowCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block>>;

constexpr std::size_t kMostThreads = 256;
using CpuList = ::fixy::FixedList<::fixy::CpuIndex, kMostThreads>;

// The CPUs of the slots of the run, in the order of the slots.
[[nodiscard]] CpuList cpus_of(bench::Spread const& spread) noexcept {
    CpuList cpus{};
    for (std::uint32_t slot = 0; slot < spread.count(); ++slot) {
        for (::fixy::CpuIndex const cpu : spread.of_slot(bench::ThreadSlot{slot})) {
            static_cast<void>(cpus.append(cpu).expect("a run has at most kMostThreads slots"));
        }
    }
    return cpus;
}

// The CPUs of a mask in increasing order.
[[nodiscard]] CpuList cpus_of(::fixy::AffinityMask const& mask) noexcept {
    CpuList cpus{};
    for (::fixy::CpuIndex const cpu : mask) {
        if (cpus.append(cpu).is_err()) break;
    }
    return cpus;
}

// The mask of the CPUs of a list.
[[nodiscard]] ::fixy::AffinityMask mask_of(CpuList const& cpus) noexcept {
    ::fixy::AffinityMask mask{};
    for (::fixy::CpuIndex const cpu : cpus.view()) {
        mask = ::fixy::AffinityLattice::join(
            mask, ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(::fixy::AffinityMask{}));
    }
    return mask;
}

// The appends of one row on a ring of its own, with one busy thread pinned to
// each CPU of busy, which spins until the timed loop ends.
[[nodiscard]] bench::Report row_beside(::fixy::TextView name, CpuList const& busy) {
    ::fixy::Box<crucible::test::OpenRing> ring_box =
        ::fixy::mint_box<crucible::test::OpenRing>(eff::testing::test().alloc);
    bench::Report report{};
    ring_box = ::fixy::with_mut(std::move(ring_box), [name, &busy, &report](crucible::test::OpenRing& ring) noexcept {
        ::foundation::core::Atomic<bool> is_done{false};
        auto const timed = [name, &ring, &report, &is_done]() noexcept {
            crucible::TraceRing::Entry entry{};
            entry.schema_hash = crucible::SchemaHash{0xABCDEF};
            report = crucible::test::with_test_entry(entry, [&ring, name](crucible::TraceRing::ValidatedEntry valid) {
                return bench::run(name, [&ring, &valid] {
                    bool const is_appended = ring.try_append(valid);
                    bench::do_not_optimize(is_appended);
                    if (!is_appended) ring.reset();
                });
            });
            is_done.store_release(true);
        };
        if (busy.size() == 0) {
            timed();
            return;
        }
        auto const spinner = [busy, &is_done](::fixy::thread::BesideIndex index) noexcept {
            bench::pin_calling_thread_to(*busy.view().get(index.raw()).expect("a busy thread for each CPU"))
                .expect("the pin of a busy thread to its CPU");
            std::uint64_t work = 1;
            while (!is_done.load_acquire()) {
                for (std::uint32_t step = 0; step < 1024; ++step) {
                    work = work * 6364136223846793005ULL + 1442695040888963407ULL;
                }
                bench::do_not_optimize(work);
            }
        };
        ::fixy::thread::run_beside_each(RowCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                        ::fixy::thread::BesideCount<kMostThreads>::check(busy.size())
                                            .expect("a row has at most kMostThreads busy threads"),
                                        spinner, timed)
            .expect("the bench starts the busy threads");
    });
    return report;
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    if (spread.source() != bench::SpreadSource::Claim) {
        bench::print("  no claimed core: other work can use the CPUs of the threads, so each row is noisy\n");
    }
    CpuList const all = cpus_of(spread);
    ::fixy::CpuIndex const producer = *all.view().get(0).expect("a run has the slot of the main thread");
    bench::pin_calling_thread_to(producer).expect("the pin of the producer to slot 0");

    // The cores of the claimed row: the producer claims its core, and the pool
    // takes one CPU of each other core of the run.  The cores of a bench run
    // are isolated CPUs, and claim_pool_cores keeps a pool off each isolated
    // CPU, so it gives no core here.  The row thus takes the rest of the rule
    // of claim_pool_cores: one CPU of each core that holds no claimed CPU, by
    // the trust of the host.
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    static_cast<void>(cc::ParallelismRule::load_host_facts(startup, bench::host_profiles_of_run()));
    cc::CpuClaims claims{};
    ::fixy::FixedArray<::fixy::CpuIndex, 1> const spin_cpu{producer};
    cc::CpuSetClaim const spin = claims.claim_each(spin_cpu.view(), 1);
    CpuList const claimed_pool = cc::ParallelismRule::with_host_topology(
        [&claims, &all](::fixy::topology::Topology const& host) noexcept {
            CpuList const free_cores = cpus_of(::fixy::topology::one_cpu_of_each_trusted_core(
                host, cc::ParallelismRule::host_trust(), mask_of(all), claims.claimed()));
            cc::CpuSetClaim const pool = claims.claim_each(free_cores.view(), kMostThreads);
            return cpus_of(pool.cpus());
        },
        [&all]() noexcept {
            CpuList rest{};
            for (::fixy::CpuIndex const cpu : all.view()) {
                if (cpu != *all.view().get(0).expect("the slot of the main thread")) {
                    static_cast<void>(rest.append(cpu).expect("a list of the CPUs of the run"));
                }
            }
            return rest;
        });
    static_cast<void>(spin);
    bench::print("  producer on CPU {}, {} CPUs in the run, {} CPUs for the claimed pool\n",
                 std::uint64_t{producer.raw()}, std::uint64_t{all.size()}, std::uint64_t{claimed_pool.size()});

    bench::Report quiet = row_beside("try_append, quiet", CpuList{});
    bench::Report const shared = row_beside("try_append, busy pool on each CPU of the run", all);
    bench::Report claimed = row_beside("try_append, busy pool off the claimed spin core", claimed_pool);
    quiet.print_text();
    shared.print_text();
    claimed.print_text();
    ::fixy::FixedArray<bench::Report, 2> const reports{std::move(quiet), std::move(claimed)};
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
