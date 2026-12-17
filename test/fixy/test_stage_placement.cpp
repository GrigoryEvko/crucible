// The CPUs that the stages of a threaded run avoid: the CPUs of the threads
// that feed the run (stage_mask_avoiding and holds_cpu_for_each_stage of
// fixy/concurrent/Pipeline.h).
//
// A stage pinned to the CPU of the producer wakes there and takes the time of
// the producer.  So no stage claim gives the CPU of a known producer, on each
// CPU of a planted tree of eight CPUs in two cache clusters.  A host with no
// free CPU beside the producer gives unpinned stages, and the pipeline then
// lets no stage spin.  The stages take the cluster of the producer first, so
// they share its last-level cache.  The plans claim in a table of their own.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/concurrent/StageCpus.h>
#include <fixy/os/Topology.h>

#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Array.h>
#include <foundation/core/Index.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::core::FixedArray;
using ::foundation::core::Index;
using ::fixy::topology::Topology;

[[nodiscard]] Topology planted_topology() noexcept {
    const eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>
        test_ctx{eff::testing::test()};
    return Topology::probe_tree(test_ctx, STAGE_CPUS_SYSFS_ROOT);
}

// The CPU of a stage that a plan pins, and the slot of a stage that runs
// unpinned.
[[nodiscard]] constexpr cc::StageCpu pinned_to(std::uint32_t cpu) noexcept {
    return cc::StageCpu::some(::fixy::CpuIndex{cpu});
}
constexpr cc::StageCpu unpinned{};

// The CPU of a slot for a report, or -1 for a stage with no CPU.
[[nodiscard]] long long reported_cpu(cc::StageCpu const& cpu) noexcept {
    for (::fixy::CpuIndex const held : cpu) {
        return held.raw();
    }
    return -1;
}

// Zero when the plan is the expected plan.  Else it reports each stage that
// differs and gives one.
template <std::size_t Stages>
[[nodiscard]] int expect_plan(::fixy::TextView what, ::fixy::View<cc::StageCpu const, Stages> got,
                              FixedArray<cc::StageCpu, Stages> const& want) noexcept {
    int failures = 0;
    for (Index<Stages> const stage : FixedArray<cc::StageCpu, Stages>::indices()) {
        if (got.at(stage) == want.at(stage)) continue;
        ::fixy::report(::fixy::Sink::Err, "{}: stage {} got CPU {}, want CPU {}\n", what, stage.raw(),
                       reported_cpu(got.at(stage)), reported_cpu(want.at(stage)));
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}

// A mask of the caller that holds the CPU of the producer gives that CPU to
// the first stage, as the claim did before a run named its producer.
[[nodiscard]] int an_unnamed_producer_shares_its_cpu() noexcept {
    Topology const topology = planted_topology();
    cc::StageCpuClaims claims{};
    cc::StageCpuClaim<4> const plan =
        cc::claim_stage_cpus<4>(claims, cc::stage_mask_avoiding(AffinityMask::range(0, 7), AffinityMask{}),
                                topology.cache_clusters(), AffinityMask{});
    return expect_plan("four stages beside a producer that the run does not name", plan.cpus(),
                       FixedArray<cc::StageCpu, 4>{pinned_to(0), pinned_to(1), pinned_to(2), pinned_to(3)});
}

// For each CPU of the planted host as the CPU of the producer, no stage of a
// run of four claims it, and each stage still gets a CPU of its own.
[[nodiscard]] int no_stage_claims_the_cpu_of_the_producer() noexcept {
    Topology const topology = planted_topology();
    int failures = 0;
    for (std::uint16_t producer = 0; producer < 8; ++producer) {
        cc::StageCpuClaims claims{};
        cc::StageCpuClaim<4> const plan = cc::claim_stage_cpus<4>(
            claims, cc::stage_mask_avoiding(AffinityMask::range(0, 7), AffinityMask::single(producer)),
            topology.cache_clusters(), AffinityMask::single(producer));
        for (cc::StageCpu const& cpu : plan.cpus()) {
            if (cpu.is_some() && cpu != pinned_to(producer)) continue;
            ::fixy::report(::fixy::Sink::Err, "a stage beside the producer on CPU {} got CPU {}\n", producer,
                           reported_cpu(cpu));
            ++failures;
        }
        if (!cc::holds_cpu_for_each_stage<4>(AffinityMask::range(0, 7), AffinityMask::single(producer))) {
            ::fixy::report(::fixy::Sink::Err, "eight CPUs hold no CPU for four stages beside CPU {}\n", producer);
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}

// A host of one CPU, the CPU of the producer: each stage runs unpinned, and
// the run has no CPU for each stage, so its stages park with no spin.
[[nodiscard]] int a_host_of_one_cpu_pins_no_stage() noexcept {
    Topology const topology = planted_topology();
    cc::StageCpuClaims claims{};
    cc::StageCpuClaim<4> const plan =
        cc::claim_stage_cpus<4>(claims, cc::stage_mask_avoiding(AffinityMask::single(0), AffinityMask::single(0)),
                                topology.cache_clusters(), AffinityMask::single(0));
    int failures = expect_plan("four stages on the one CPU of the producer", plan.cpus(),
                               FixedArray<cc::StageCpu, 4>{unpinned, unpinned, unpinned, unpinned});
    failures += cc::holds_cpu_for_each_stage<4>(AffinityMask::single(0), AffinityMask::single(0)) ? 1 : 0;
    return failures == 0 ? 0 : 1;
}

// A host of two CPUs: the one CPU beside the producer takes the first stage,
// each other stage runs unpinned, and the stages park with no spin.
[[nodiscard]] int a_host_of_two_cpus_leaves_stages_unpinned() noexcept {
    Topology const topology = planted_topology();
    cc::StageCpuClaims claims{};
    cc::StageCpuClaim<4> const plan =
        cc::claim_stage_cpus<4>(claims, cc::stage_mask_avoiding(AffinityMask::range(0, 1), AffinityMask::single(0)),
                                topology.cache_clusters(), AffinityMask::single(0));
    int failures = expect_plan("four stages on two CPUs beside the producer on CPU 0", plan.cpus(),
                               FixedArray<cc::StageCpu, 4>{pinned_to(1), unpinned, unpinned, unpinned});
    failures += cc::holds_cpu_for_each_stage<4>(AffinityMask::range(0, 1), AffinityMask::single(0)) ? 1 : 0;
    return failures == 0 ? 0 : 1;
}

// A host of six CPUs: the four stages take the CPUs beside the producer, in
// the order of the clusters, and the run lets its stages spin.
[[nodiscard]] int a_host_of_six_cpus_has_room_for_each_stage() noexcept {
    Topology const topology = planted_topology();
    cc::StageCpuClaims claims{};
    cc::StageCpuClaim<4> const plan =
        cc::claim_stage_cpus<4>(claims, cc::stage_mask_avoiding(AffinityMask::range(0, 5), AffinityMask::single(0)),
                                topology.cache_clusters(), AffinityMask::single(0));
    int failures = expect_plan("four stages on six CPUs beside the producer on CPU 0", plan.cpus(),
                               FixedArray<cc::StageCpu, 4>{pinned_to(1), pinned_to(2), pinned_to(3), pinned_to(4)});
    failures += cc::holds_cpu_for_each_stage<4>(AffinityMask::range(0, 5), AffinityMask::single(0)) ? 0 : 1;
    return failures == 0 ? 0 : 1;
}

// A producer on CPU 5 of the second cluster: the stages take the other CPUs of
// its cluster first, so they share its last-level cache, and the stage past
// that room takes the first cluster.  With no producer named, the same mask
// fills the first cluster.
[[nodiscard]] int the_stages_share_the_cluster_of_the_producer() noexcept {
    Topology const topology = planted_topology();
    cc::StageCpuClaims claims{};
    cc::StageCpuClaim<4> const plan =
        cc::claim_stage_cpus<4>(claims, cc::stage_mask_avoiding(AffinityMask::range(0, 7), AffinityMask::single(5)),
                                topology.cache_clusters(), AffinityMask::single(5));
    return expect_plan("four stages beside the producer on CPU 5", plan.cpus(),
                       FixedArray<cc::StageCpu, 4>{pinned_to(4), pinned_to(6), pinned_to(7), pinned_to(0)});
}

}  // namespace

int main() {
    int failures = 0;
    failures += an_unnamed_producer_shares_its_cpu();
    failures += no_stage_claims_the_cpu_of_the_producer();
    failures += a_host_of_one_cpu_pins_no_stage();
    failures += a_host_of_two_cpus_leaves_stages_unpinned();
    failures += a_host_of_six_cpus_has_room_for_each_stage();
    failures += the_stages_share_the_cluster_of_the_producer();
    return failures == 0 ? 0 : 1;
}
