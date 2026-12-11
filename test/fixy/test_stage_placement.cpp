// The CPUs that the stages of a threaded run avoid: the CPUs of the threads
// that feed the run (stage_mask_avoiding and holds_cpu_for_each_stage of
// fixy/concurrent/Pipeline.h).
//
// A stage pinned to the CPU of the producer wakes there and takes the time of
// the producer.  So no stage claim gives the CPU of a known producer, on each
// CPU of a planted tree of eight CPUs in two cache clusters.  A host with no
// free CPU beside the producer gives unpinned stages, and the pipeline then
// lets no stage spin.  The plans claim in a table of their own.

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
    const eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>> test_ctx{
        eff::testing::test()};
    return Topology::probe_tree(test_ctx, STAGE_CPUS_SYSFS_ROOT);
}

// Zero when the plan is the expected plan.  Else it reports each stage that
// differs and gives one.  -1 is no CPU.
template <std::size_t Stages>
[[nodiscard]] int expect_plan(::fixy::TextView what, ::fixy::View<int const, Stages> got,
                              FixedArray<int, Stages> const& want) noexcept {
    int failures = 0;
    for (Index<Stages> const stage : FixedArray<int, Stages>::indices()) {
        if (got.at(stage) == want.at(stage)) continue;
        ::fixy::report(::fixy::Sink::Err, "{}: stage {} got CPU {}, want CPU {}\n", what, stage.raw(), got.at(stage),
                       want.at(stage));
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}

// A mask of the caller that holds the CPU of the producer gives that CPU to
// the first stage, as the claim did before a run named its producer.
[[nodiscard]] int an_unnamed_producer_shares_its_cpu() noexcept {
    Topology const topology = planted_topology();
    cc::StageCpuClaims claims{};
    cc::StageCpuClaim<4> const plan = cc::claim_stage_cpus<4>(
        claims, cc::stage_mask_avoiding(AffinityMask::range(0, 7), AffinityMask{}), topology.cache_clusters());
    return expect_plan("four stages beside a producer that the run does not name", plan.cpus(),
                       FixedArray<int, 4>{0, 1, 2, 3});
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
            topology.cache_clusters());
        for (int const cpu : plan.cpus()) {
            if (cpu >= 0 && cpu != producer) continue;
            ::fixy::report(::fixy::Sink::Err, "a stage beside the producer on CPU {} got CPU {}\n", producer, cpu);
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
    cc::StageCpuClaim<4> const plan = cc::claim_stage_cpus<4>(
        claims, cc::stage_mask_avoiding(AffinityMask::single(0), AffinityMask::single(0)), topology.cache_clusters());
    int failures =
        expect_plan("four stages on the one CPU of the producer", plan.cpus(), FixedArray<int, 4>{-1, -1, -1, -1});
    failures += cc::holds_cpu_for_each_stage<4>(AffinityMask::single(0), AffinityMask::single(0)) ? 1 : 0;
    return failures == 0 ? 0 : 1;
}

// A host of two CPUs: the one CPU beside the producer takes the first stage,
// each other stage runs unpinned, and the stages park with no spin.
[[nodiscard]] int a_host_of_two_cpus_leaves_stages_unpinned() noexcept {
    Topology const topology = planted_topology();
    cc::StageCpuClaims claims{};
    cc::StageCpuClaim<4> const plan = cc::claim_stage_cpus<4>(
        claims, cc::stage_mask_avoiding(AffinityMask::range(0, 1), AffinityMask::single(0)), topology.cache_clusters());
    int failures = expect_plan("four stages on two CPUs beside the producer on CPU 0", plan.cpus(),
                               FixedArray<int, 4>{1, -1, -1, -1});
    failures += cc::holds_cpu_for_each_stage<4>(AffinityMask::range(0, 1), AffinityMask::single(0)) ? 1 : 0;
    return failures == 0 ? 0 : 1;
}

// A host of six CPUs: the four stages take the CPUs beside the producer, in
// the order of the clusters, and the run lets its stages spin.
[[nodiscard]] int a_host_of_six_cpus_has_room_for_each_stage() noexcept {
    Topology const topology = planted_topology();
    cc::StageCpuClaims claims{};
    cc::StageCpuClaim<4> const plan = cc::claim_stage_cpus<4>(
        claims, cc::stage_mask_avoiding(AffinityMask::range(0, 5), AffinityMask::single(0)), topology.cache_clusters());
    int failures = expect_plan("four stages on six CPUs beside the producer on CPU 0", plan.cpus(),
                               FixedArray<int, 4>{1, 2, 3, 4});
    failures += cc::holds_cpu_for_each_stage<4>(AffinityMask::range(0, 5), AffinityMask::single(0)) ? 0 : 1;
    return failures == 0 ? 0 : 1;
}

}  // namespace

int main() {
    int failures = 0;
    failures += an_unnamed_producer_shares_its_cpu();
    failures += no_stage_claims_the_cpu_of_the_producer();
    failures += a_host_of_one_cpu_pins_no_stage();
    failures += a_host_of_two_cpus_leaves_stages_unpinned();
    failures += a_host_of_six_cpus_has_room_for_each_stage();
    return failures == 0 ? 0 : 1;
}
