// The CPUs of the stages of a threaded run: the CPUs that they avoid, the CPUs
// of the threads that feed the run, and the pin of each stage (stage_mask_avoiding,
// place_stages and reserves_core_for_each_stage of fixy/concurrent/Pipeline.h).
//
// A stage pinned to the CPU of the producer wakes there and takes the time of
// the producer.  So no stage claim gives the CPU of a known producer, on each
// CPU of a planted tree of eight CPUs in two cache clusters.  A host with no
// free CPU beside the producer gives unpinned stages.  The stages take the
// cluster of the producer first, so they share its last-level cache.  A stage
// pins to one CPU only on an isolated CPU.  On each other CPU, also in a mask
// narrower than the host, each stage begins on the L3 group of its CPU, or on its
// node on a host with no named L3 group, and it keeps the node.  So the stages of
// two processes do not pile onto the same CPUs, and the stages spin only with a
// reserved core for each stage.  The plans claim in a table of their own.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/concurrent/StageCpus.h>
#include <fixy/os/CpuList.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Topology.h>

#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Array.h>
#include <foundation/core/Index.h>
#include <foundation/effects/Ctx.h>

#include "shape_tree.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::core::FixedArray;
using ::foundation::core::Index;
using ::fixy::topology::Topology;

// The trust of a host that keeps the SMT pairs of its declaration.
constexpr ::fixy::topology::HostTrust kDeclared =
    ::fixy::topology::HostTrust::of_declaration(::fixy::topology::SmtDeclaration::trusted);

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
    cc::CpuClaims claims{};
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
        cc::CpuClaims claims{};
        cc::StageCpuClaim<4> const plan = cc::claim_stage_cpus<4>(
            claims, cc::stage_mask_avoiding(AffinityMask::range(0, 7), AffinityMask::single(producer)),
            topology.cache_clusters(), AffinityMask::single(producer));
        for (cc::StageCpu const& cpu : plan.cpus()) {
            if (cpu.is_some() && cpu != pinned_to(producer)) continue;
            ::fixy::report(::fixy::Sink::Err, "a stage beside the producer on CPU {} got CPU {}\n", producer,
                           reported_cpu(cpu));
            ++failures;
        }
        // The eight CPUs are the whole host, which each process shares, so
        // they reserve no core and the stages do not spin.
        if (cc::reserves_core_for_each_stage<4>(cc::CpuClaims{}, topology, kDeclared, AffinityMask::range(0, 7),
                                                AffinityMask::single(producer))) {
            ::fixy::report(::fixy::Sink::Err, "the shared host reserves a core for each stage beside CPU {}\n",
                           producer);
            ++failures;
        }
        // Other processes can use the seven CPUs beside the producer, and each stage can have one.
        if (!cc::allows_core_for_each_stage<4>(cc::CpuClaims{}, topology, kDeclared, AffinityMask::range(0, 7),
                                               AffinityMask::single(producer))) {
            ::fixy::report(::fixy::Sink::Err, "the shared host allows no core for each stage beside CPU {}\n",
                           producer);
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}

// A host of one CPU, the CPU of the producer: each stage runs unpinned, and
// the run has no CPU for each stage, so its stages park with no spin.
[[nodiscard]] int a_host_of_one_cpu_pins_no_stage() noexcept {
    Topology const topology = planted_topology();
    cc::CpuClaims claims{};
    cc::StageCpuClaim<4> const plan =
        cc::claim_stage_cpus<4>(claims, cc::stage_mask_avoiding(AffinityMask::single(0), AffinityMask::single(0)),
                                topology.cache_clusters(), AffinityMask::single(0));
    int failures = expect_plan("four stages on the one CPU of the producer", plan.cpus(),
                               FixedArray<cc::StageCpu, 4>{unpinned, unpinned, unpinned, unpinned});
    failures += cc::reserves_core_for_each_stage<4>(cc::CpuClaims{}, topology, kDeclared, AffinityMask::single(0),
                                                    AffinityMask::single(0))
                  ? 1
                  : 0;
    return failures == 0 ? 0 : 1;
}

// A host of two CPUs: the one CPU beside the producer takes the first stage,
// each other stage runs unpinned, and the stages park with no spin.  The test
// of the spin claims in a table of its own, so the claims of the plan do not
// count as busy.
[[nodiscard]] int a_host_of_two_cpus_leaves_stages_unpinned() noexcept {
    Topology const topology = planted_topology();
    cc::CpuClaims claims{};
    cc::StageCpuClaim<4> const plan =
        cc::claim_stage_cpus<4>(claims, cc::stage_mask_avoiding(AffinityMask::range(0, 1), AffinityMask::single(0)),
                                topology.cache_clusters(), AffinityMask::single(0));
    int failures = expect_plan("four stages on two CPUs beside the producer on CPU 0", plan.cpus(),
                               FixedArray<cc::StageCpu, 4>{pinned_to(1), unpinned, unpinned, unpinned});
    failures += cc::reserves_core_for_each_stage<4>(cc::CpuClaims{}, topology, kDeclared, AffinityMask::range(0, 1),
                                                    AffinityMask::single(0))
                  ? 1
                  : 0;
    return failures == 0 ? 0 : 1;
}

// A mask of six CPUs: the four stages claim the CPUs beside the producer, in the
// order of the clusters.  The mask is narrower than the host, and other processes
// can share it, so the run does not let its stages spin.
// The run can have a core for each stage there, and with four CPUs it cannot.
[[nodiscard]] int a_mask_of_six_cpus_has_room_for_each_stage() noexcept {
    Topology const topology = planted_topology();
    cc::CpuClaims claims{};
    cc::StageCpuClaim<4> const plan =
        cc::claim_stage_cpus<4>(claims, cc::stage_mask_avoiding(AffinityMask::range(0, 5), AffinityMask::single(0)),
                                topology.cache_clusters(), AffinityMask::single(0));
    int failures = expect_plan("four stages on six CPUs beside the producer on CPU 0", plan.cpus(),
                               FixedArray<cc::StageCpu, 4>{pinned_to(1), pinned_to(2), pinned_to(3), pinned_to(4)});
    failures += cc::reserves_core_for_each_stage<4>(cc::CpuClaims{}, topology, kDeclared, AffinityMask::range(0, 5),
                                                    AffinityMask::single(0))
                  ? 1
                  : 0;
    failures += cc::allows_core_for_each_stage<4>(cc::CpuClaims{}, topology, kDeclared, AffinityMask::range(0, 5),
                                                  AffinityMask::single(0))
                  ? 0
                  : 1;
    failures += cc::allows_core_for_each_stage<4>(cc::CpuClaims{}, topology, kDeclared, AffinityMask::range(0, 3),
                                                  AffinityMask::single(0))
                  ? 1
                  : 0;
    return failures == 0 ? 0 : 1;
}

// A producer on CPU 5 of the second cluster: the stages take the other CPUs of
// its cluster first, so they share its last-level cache, and the stage past
// that room takes the first cluster.  With no producer named, the same mask
// fills the first cluster.
[[nodiscard]] int the_stages_share_the_cluster_of_the_producer() noexcept {
    Topology const topology = planted_topology();
    cc::CpuClaims claims{};
    cc::StageCpuClaim<4> const plan =
        cc::claim_stage_cpus<4>(claims, cc::stage_mask_avoiding(AffinityMask::range(0, 7), AffinityMask::single(5)),
                                topology.cache_clusters(), AffinityMask::single(5));
    return expect_plan("four stages beside the producer on CPU 5", plan.cpus(),
                       FixedArray<cc::StageCpu, 4>{pinned_to(4), pinned_to(6), pinned_to(7), pinned_to(0)});
}

// The mask of a pin for a report, or "none" for a stage that runs unpinned.
[[nodiscard]] ::fixy::FixedText<256> reported_pin(cc::StagePin const& pin) noexcept {
    ::fixy::FixedText<256> text{};
    pin.match(
        [&text](cc::StageMasks const& masks) noexcept {
            static_cast<void>(::fixy::topology::append_cpu_list(text, masks.begin));
            text.append(::fixy::TextView{" and then "}).expect("two lists fit 256 characters");
            static_cast<void>(::fixy::topology::append_cpu_list(text, masks.keep()));
        },
        [&text]() noexcept { text.append(::fixy::TextView{"none"}).expect("a word fits 256 characters"); });
    return text;
}

// Zero when the pins are the expected pins.  Else it reports each stage that
// differs and gives one.
[[nodiscard]] int expect_pins(::fixy::TextView what, FixedArray<cc::StagePin, 4> const& got,
                              FixedArray<cc::StagePin, 4> const& want) noexcept {
    int failures = 0;
    for (Index<4> const stage : FixedArray<cc::StagePin, 4>::indices()) {
        if (got.at(stage) == want.at(stage)) continue;
        ::fixy::FixedText<256> const got_text = reported_pin(got.at(stage));
        ::fixy::FixedText<256> const want_text = reported_pin(want.at(stage));
        ::fixy::report(::fixy::Sink::Err, "{}: stage {} got the pin {}, want {}\n", what, stage.raw(), got_text.view(),
                       want_text.view());
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}

[[nodiscard]] AffinityMask mask_of(::fixy::TextView list) noexcept {
    return ::fixy::topology::parse_cpu_list(list).expect("a planted list names CPUs of a mask");
}

// The pin of a stage that begins on the CPUs of the list and keeps them.
[[nodiscard]] cc::StagePin pin_of(::fixy::TextView list) noexcept {
    return cc::StagePin::some(cc::StageMasks{.begin = mask_of(list)});
}

// The pin of a stage that begins on the CPUs of the first list and keeps the CPUs
// of both.
[[nodiscard]] cc::StagePin pin_of(::fixy::TextView begin, ::fixy::TextView beside) noexcept {
    return cc::StagePin::some(cc::StageMasks{.begin = mask_of(begin), .beside = cc::NodeCpus{mask_of(beside)}});
}

// The whole host, which each process shares: each stage begins on the L3 group of
// its CPU and keeps the node, each cut to the mask with no CPU of the producer.  The
// host has two nodes of two groups of four CPUs.  The group of the producer has no
// core for the fourth stage, which takes the other group of the same node, on the
// first node and on the second one.  Two
// processes, each with its own table of claims, give the same masks, so no
// stage of either pins to one CPU that the other pins to.
[[nodiscard]] int a_shared_host_gives_each_stage_its_group_and_its_node() noexcept {
    shape_tree::ShapeTree const tree{};
    for (std::uint32_t cpu = 0; cpu < 16; ++cpu) {
        shape_tree::PlantText const self = shape_tree::ShapeTree::number(cpu);
        std::uint32_t const group_begin = cpu - cpu % 4;
        shape_tree::PlantText const group = shape_tree::ShapeTree::range(group_begin, group_begin + 3);
        tree.cpu(cpu, 0, cpu, self.view());
        tree.cache(cpu, 0, 3, "Unified", "32768K", group.view());
    }
    tree.node(0, "0-7", "10 20");
    tree.node(1, "8-15", "20 10");
    Topology const topology = shape_tree::probe(tree);
    cc::CpuClaims first_claims{};
    cc::CpuClaims second_claims{};
    auto const first =
        cc::place_stages<4>(first_claims, topology, kDeclared, AffinityMask::range(0, 15), AffinityMask::single(5));
    auto const second =
        cc::place_stages<4>(second_claims, topology, kDeclared, AffinityMask::range(0, 15), AffinityMask::single(5));
    cc::StagePin const near_the_producer = pin_of("4,6-7", "0-4,6-7");
    FixedArray<cc::StagePin, 4> const want{near_the_producer, near_the_producer, near_the_producer,
                                           pin_of("0-3", "0-4,6-7")};
    cc::CpuClaims far_claims{};
    auto const on_second_node =
        cc::place_stages<4>(far_claims, topology, kDeclared, AffinityMask::range(0, 15), AffinityMask::single(13));
    cc::StagePin const near_the_far_producer = pin_of("12,14-15", "8-12,14-15");
    return expect_pins("four stages of one process on a shared host", first.at(::foundation::core::index<1>()), want)
         + expect_pins("four stages of a second process on a shared host", second.at(::foundation::core::index<1>()),
                       want)
         + expect_pins("four stages beside a producer on the second node",
                       on_second_node.at(::foundation::core::index<1>()),
                       FixedArray<cc::StagePin, 4>{near_the_far_producer, near_the_far_producer, near_the_far_producer,
                                                   pin_of("8-11", "8-12,14-15")});
}

// A pool holds two cores of the group of the producer and three of the first group of
// its node.  So one stage has a core beside the producer, and the other three share
// the last-level cache of the group of the node that has a core for each of them.
[[nodiscard]] int stages_past_a_full_group_take_the_widest_group_of_the_node() noexcept {
    shape_tree::ShapeTree const tree{};
    for (std::uint32_t cpu = 0; cpu < 12; ++cpu) {
        shape_tree::PlantText const self = shape_tree::ShapeTree::number(cpu);
        std::uint32_t const group_begin = cpu - cpu % 4;
        shape_tree::PlantText const group = shape_tree::ShapeTree::range(group_begin, group_begin + 3);
        tree.cpu(cpu, 0, cpu, self.view());
        tree.cache(cpu, 0, 3, "Unified", "32768K", group.view());
    }
    tree.node(0, "0-11", "10");
    Topology const topology = shape_tree::probe(tree);
    cc::CpuClaims claims{};
    FixedArray<::fixy::CpuIndex, 5> const pool_cpus{::fixy::CpuIndex{1}, ::fixy::CpuIndex{2}, ::fixy::CpuIndex{3},
                                                    ::fixy::CpuIndex{6}, ::fixy::CpuIndex{7}};
    cc::CpuSetClaim const pool = claims.claim_each(pool_cpus.view(), pool_cpus.size());
    auto const placement =
        cc::place_stages<4>(claims, topology, kDeclared, AffinityMask::range(0, 11), AffinityMask::single(5));
    cc::StagePin const past_the_group = pin_of("8-11", "0-4,6-11");
    return expect_pins(
        "four stages beside a pool", placement.at(::foundation::core::index<1>()),
        FixedArray<cc::StagePin, 4>{pin_of("4,6-7", "0-4,6-11"), past_the_group, past_the_group, past_the_group});
}

// The pins of four stages beside the producer of a shared host of Cpus CPUs whose
// sysfs names no L3 cache, with the nodes that plant writes.
template <std::uint16_t Cpus, class PlantNodes>
[[nodiscard]] FixedArray<cc::StagePin, 4> pins_with_no_l3_group(::fixy::CpuIndex producer,
                                                                PlantNodes const& plant) noexcept {
    shape_tree::ShapeTree const tree{};
    for (std::uint32_t cpu = 0; cpu < Cpus; ++cpu) {
        shape_tree::PlantText const self = shape_tree::ShapeTree::number(cpu);
        tree.cpu(cpu, 0, cpu, self.view());
        tree.cache(cpu, 0, 2, "Unified", "1024K", self.view());
    }
    plant(tree);
    Topology const topology = shape_tree::probe(tree);
    cc::CpuClaims claims{};
    auto const placement = cc::place_stages<4>(
        claims, topology, kDeclared, AffinityMask::range(0, Cpus - 1),
        ::foundation::algebra::lattices::mask_of_cpu(producer).expect("a CPU of the planted host has a mask"));
    return placement.at(::foundation::core::index<1>());
}

// A shared host with no named L3 group: each stage takes the mask of the node of
// its CPU, and on a CPU in no node the mask of the caller, with no CPU of the
// producer.  No stage pins to one CPU, which a stage of a second process would
// pin to as well.  The stages of a producer on the second node stay there.  The
// second tree names a node of CPU 0 only, because a tree
// with no node reads as one node of the online CPUs of the real host.
[[nodiscard]] int a_shared_host_with_no_l3_group_gives_the_node() noexcept {
    ::fixy::CpuIndex const first_cpu{0};
    FixedArray<cc::StagePin, 4> const two_nodes =
        pins_with_no_l3_group<8>(first_cpu, [](shape_tree::ShapeTree const& tree) noexcept {
            tree.node(0, "0-3", "10 20");
            tree.node(1, "4-7", "20 10");
        });
    FixedArray<cc::StagePin, 4> const no_node = pins_with_no_l3_group<8>(
        first_cpu, [](shape_tree::ShapeTree const& tree) noexcept { tree.node(0, "0", "10"); });
    FixedArray<cc::StagePin, 4> const on_second_node =
        pins_with_no_l3_group<16>(::fixy::CpuIndex{13}, [](shape_tree::ShapeTree const& tree) noexcept {
            tree.node(0, "0-7", "10 20");
            tree.node(1, "8-15", "20 10");
        });
    cc::StagePin const second_node = pin_of("8-12,14-15");
    return expect_pins("four stages beside a producer on the second node with no L3 group", on_second_node,
                       FixedArray<cc::StagePin, 4>{second_node, second_node, second_node, second_node})
         + expect_pins("four stages on two nodes with no L3 group", two_nodes,
                       FixedArray<cc::StagePin, 4>{pin_of("1-3"), pin_of("1-3"), pin_of("1-3"), pin_of("4-7")})
         + expect_pins("four stages on CPUs in no L3 group and no node", no_node,
                       FixedArray<cc::StagePin, 4>{pin_of("1-7"), pin_of("1-7"), pin_of("1-7"), pin_of("1-7")});
}

// Two ranks of one container, whose cpuset is narrower than the host: each stage
// takes the CPUs of the mask near its CPU, and no stage of a rank pins to one CPU
// that a stage of the other rank pins to.
[[nodiscard]] int two_ranks_of_one_cpuset_pin_to_no_single_cpu() noexcept {
    Topology const topology = planted_topology();
    cc::CpuClaims first_claims{};
    cc::CpuClaims second_claims{};
    auto const first =
        cc::place_stages<4>(first_claims, topology, kDeclared, AffinityMask::range(0, 5), AffinityMask::single(0));
    auto const second =
        cc::place_stages<4>(second_claims, topology, kDeclared, AffinityMask::range(0, 5), AffinityMask::single(0));
    cc::StagePin const near_the_producer = pin_of("1-3", "1-5");
    FixedArray<cc::StagePin, 4> const want{near_the_producer, near_the_producer, near_the_producer,
                                           pin_of("4-5", "1-5")};
    return expect_pins("four stages of one rank in a cpuset of six CPUs", first.at(::foundation::core::index<1>()),
                       want)
         + expect_pins("four stages of a second rank in that cpuset", second.at(::foundation::core::index<1>()), want);
}

// Plants a host of eight CPUs in two L3 groups, with CPU 4 to CPU 7 isolated.
[[nodiscard]] Topology probe_host_with_a_fence() noexcept {
    shape_tree::ShapeTree const tree{};
    for (std::uint32_t cpu = 0; cpu < 8; ++cpu) {
        shape_tree::PlantText const self = shape_tree::ShapeTree::number(cpu);
        shape_tree::PlantText const group =
            cpu < 4 ? shape_tree::ShapeTree::range(0, 3) : shape_tree::ShapeTree::range(4, 7);
        tree.cpu(cpu, 0, cpu, self.view());
        tree.cache(cpu, 0, 3, "Unified", "32768K", group.view());
    }
    tree.node(0, "0-7", "10");
    tree.write("devices/system/cpu/isolated", "4-7");
    return shape_tree::probe(tree);
}

// A process outside the fence: its mask holds each CPU that the fence leaves, as
// the mask of each other process of the host, so its stages share the group.
[[nodiscard]] int a_process_beside_a_fence_shares_the_group() noexcept {
    Topology const topology = probe_host_with_a_fence();
    cc::CpuClaims claims{};
    auto const placement = cc::place_stages<4>(claims, topology, kDeclared, AffinityMask::range(0, 3), AffinityMask{});
    int failures = expect_pins("four stages beside a fence", placement.at(::foundation::core::index<1>()),
                               FixedArray<cc::StagePin, 4>{pin_of("0-3"), pin_of("0-3"), pin_of("0-3"), pin_of("0-3")});
    failures += cc::reserves_core_for_each_stage<4>(cc::CpuClaims{}, topology, kDeclared, AffinityMask::range(0, 3),
                                                    AffinityMask{})
                  ? 1
                  : 0;
    return failures;
}

// The isolated CPUs in the mask of a process are a reservation: the stages pin to
// them one CPU each, and the run spins.
[[nodiscard]] int isolated_cpus_take_the_stages() noexcept {
    Topology const topology = probe_host_with_a_fence();
    cc::CpuClaims claims{};
    auto const placement =
        cc::place_stages<4>(claims, topology, kDeclared, AffinityMask::range(0, 7), AffinityMask::single(0));
    int failures = expect_pins("four stages beside four isolated CPUs", placement.at(::foundation::core::index<1>()),
                               FixedArray<cc::StagePin, 4>{pin_of("4"), pin_of("5"), pin_of("6"), pin_of("7")});
    failures += cc::reserves_core_for_each_stage<4>(cc::CpuClaims{}, topology, kDeclared, AffinityMask::range(0, 7),
                                                    AffinityMask::single(0))
                  ? 0
                  : 1;
    return failures;
}

}  // namespace

int main() {
    int failures = 0;
    failures += an_unnamed_producer_shares_its_cpu();
    failures += no_stage_claims_the_cpu_of_the_producer();
    failures += a_host_of_one_cpu_pins_no_stage();
    failures += a_host_of_two_cpus_leaves_stages_unpinned();
    failures += a_mask_of_six_cpus_has_room_for_each_stage();
    failures += the_stages_share_the_cluster_of_the_producer();
    failures += a_shared_host_gives_each_stage_its_group_and_its_node();
    failures += stages_past_a_full_group_take_the_widest_group_of_the_node();
    failures += a_shared_host_with_no_l3_group_gives_the_node();
    failures += two_ranks_of_one_cpuset_pin_to_no_single_cpu();
    failures += a_process_beside_a_fence_shares_the_group();
    failures += isolated_cpus_take_the_stages();
    return failures == 0 ? 0 : 1;
}
