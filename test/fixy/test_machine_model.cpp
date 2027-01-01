// The trust of fixy/os/MachineModel.h on a planted host with SMT: a trusted
// SMT level gives one CPU of each core, an SMT level that is not trusted
// makes each CPU a core of its own, and each new measure moves the level.
// Then the reservation of a process, the L3 group of a CPU and the CPUs near it.

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Topology.h>

#include "shape_tree.h"

#include <cstdint>

namespace {

using namespace ::fixy::topology;
using shape_tree::kTest;
using shape_tree::mask;
using shape_tree::PlantText;
using shape_tree::probe;
using shape_tree::ShapeTree;

// One L3 group of 4 cores with SMT: CPU k and CPU k + 4 share core k.
[[nodiscard]] Topology probe_smt_host(ShapeTree const& tree) {
    for (std::uint32_t core = 0; core < 4; ++core) {
        PlantText const pair = ShapeTree::pair(core, core + 4);
        for (std::uint32_t const cpu : ::fixy::FixedArray<std::uint32_t, 2>{core, core + 4}) {
            tree.cpu(cpu, 0, core, pair.view());
            tree.cache(cpu, 0, 1, "Data", "32K", pair.view());
            tree.cache(cpu, 1, 2, "Unified", "1024K", pair.view());
            tree.cache(cpu, 2, 3, "Unified", "32768K", "0-7");
        }
    }
    tree.node(0, "0-7", "10");
    return probe(tree);
}

// The default of each declaration, and a change of one level.
void test_trust_of_each_declaration() {
    LevelTrust const declared = LevelTrust::of_declaration(SmtDeclaration::trusted);
    LevelTrust const unconfirmed = LevelTrust::of_declaration(SmtDeclaration::unconfirmed);
    CRUCIBLE_TEST_ASSERT(kTest, declared.confidence(TopologyLevel::sibling) == LevelConfidence::declared);
    CRUCIBLE_TEST_ASSERT(kTest, unconfirmed.confidence(TopologyLevel::sibling) == LevelConfidence::unconfirmed);
    CRUCIBLE_TEST_ASSERT(kTest, unconfirmed.confidence(TopologyLevel::l3_group) == LevelConfidence::declared);
    LevelTrust const measured = unconfirmed.with(TopologyLevel::sibling, LevelConfidence::measured);
    CRUCIBLE_TEST_ASSERT(kTest,
                         measured.is_trusted(TopologyLevel::sibling) && measured.is_trusted(TopologyLevel::node));
    CRUCIBLE_TEST_ASSERT(kTest, measured.with(TopologyLevel::sibling, LevelConfidence::declared) == declared);
    ::fixy::check::pass(kTest, "  a declaration gives the default of each level, and with changes one level\n");
}

// The trust of a host whose calibration measured the levels on the covered
// CPUs, with the trusted declaration on each other CPU.
[[nodiscard]] HostTrust measured_on(LevelTrust levels, AffinityMask const& covered) {
    return HostTrust::of_measure(MeasuredTrust{.levels = levels, .covered = covered}, SmtDeclaration::trusted);
}

// A trusted SMT level keeps one CPU of each core, and a level that is not
// trusted keeps each CPU.
void test_trusted_cores_follow_the_sibling_level() {
    ShapeTree const tree{};
    Topology const topo = probe_smt_host(tree);
    HostTrust const declared = HostTrust::of_declaration(SmtDeclaration::trusted);
    HostTrust const unconfirmed = HostTrust::of_declaration(SmtDeclaration::unconfirmed);
    AffinityMask const all = topo.online_cpus();
    LevelTrust const no_pairs =
        LevelTrust::of_declaration(SmtDeclaration::trusted).with(TopologyLevel::sibling, LevelConfidence::contradicted);
    HostTrust const contradicted = measured_on(no_pairs, all);
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, declared, all, AffinityMask{}) == mask("0-3"));
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, unconfirmed, all, AffinityMask{}) == mask("0-7"));
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, contradicted, all, AffinityMask{}) == mask("0-7"));
    CRUCIBLE_TEST_ASSERT(kTest, trusted_siblings_of(topo, declared, CpuIndex{0}) == mask("4"));
    CRUCIBLE_TEST_ASSERT(kTest, trusted_siblings_of(topo, unconfirmed, CpuIndex{0}).is_empty());
    // A busy CPU keeps its whole core out of a trusted level, and only itself
    // out of a level that is not trusted.
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, declared, all, mask("5")) == mask("0,2-3"));
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, unconfirmed, all, mask("5")) == mask("0-4,6-7"));
    // The one L3 group of the host has 8 CPUs, and the count of its cores
    // follows the same level.
    CRUCIBLE_TEST_ASSERT(kTest, largest_l3_group_cores(topo, declared) == 4);
    CRUCIBLE_TEST_ASSERT(kTest, largest_l3_group_cores(topo, unconfirmed) == 8);
    CRUCIBLE_TEST_ASSERT(kTest, largest_l3_group_cores(topo, contradicted) == 8);
    ::fixy::check::pass(kTest, "  a trusted SMT level gives one CPU of each core, and else each CPU\n");
}

// A measure speaks only for the cores that its covered CPUs hold whole: the
// two CPUs of a pair of the covered set count as two cores, and each other
// core keeps the declaration, also a core with only one CPU in the set.
void test_measure_covers_only_its_cores() {
    ShapeTree const tree{};
    Topology const topo = probe_smt_host(tree);
    AffinityMask const all = topo.online_cpus();
    LevelTrust const no_pairs =
        LevelTrust::of_declaration(SmtDeclaration::trusted).with(TopologyLevel::sibling, LevelConfidence::contradicted);
    HostTrust const two_cores = measured_on(no_pairs, mask("0-1,4-5"));
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, two_cores, all, AffinityMask{}) == mask("0-5"));
    CRUCIBLE_TEST_ASSERT(kTest, trusted_siblings_of(topo, two_cores, CpuIndex{4}).is_empty());
    CRUCIBLE_TEST_ASSERT(kTest, trusted_siblings_of(topo, two_cores, CpuIndex{2}) == mask("6"));
    HostTrust const halves = measured_on(no_pairs, mask("0-2,4"));
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, halves, all, AffinityMask{}) == mask("0-4"));
    CRUCIBLE_TEST_ASSERT(kTest, halves.trust_of_core(topo, CpuIndex{1})
                                    == LevelTrust::of_declaration(SmtDeclaration::trusted));
    CRUCIBLE_TEST_ASSERT(kTest, halves.trust_of_core(topo, CpuIndex{4}) == no_pairs);
    ::fixy::check::pass(kTest, "  a measure speaks only for the cores that it covered whole\n");
}

// The drift of the SMT level of a guest over four calibrations: the pairs
// share no core, then share one, then hold, and a probe that cannot tell
// keeps the level.  The placement follows each step.
void test_drift_of_the_sibling_level() {
    ShapeTree const tree{};
    Topology const topo = probe_smt_host(tree);
    AffinityMask const all = topo.online_cpus();
    LevelTrust const first = LevelTrust::of_declaration(SmtDeclaration::unconfirmed)
                                 .observe(TopologyLevel::sibling, LevelConfidence::contradicted);
    CRUCIBLE_TEST_ASSERT(kTest, first.confidence(TopologyLevel::sibling) == LevelConfidence::contradicted);
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, measured_on(first, all), all, AffinityMask{})
                                    == mask("0-7"));
    LevelTrust const moved = first.observe(TopologyLevel::sibling, LevelConfidence::measured);
    CRUCIBLE_TEST_ASSERT(kTest, moved.confidence(TopologyLevel::sibling) == LevelConfidence::measured);
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, measured_on(moved, all), all, AffinityMask{})
                                    == mask("0-3"));
    LevelTrust const held = moved.observe(TopologyLevel::sibling, LevelConfidence::measured);
    CRUCIBLE_TEST_ASSERT(kTest, held.confidence(TopologyLevel::sibling) == LevelConfidence::stable);
    CRUCIBLE_TEST_ASSERT(kTest, held.observe(TopologyLevel::sibling, LevelConfidence::declared) == held);
    CRUCIBLE_TEST_ASSERT(kTest, held.confidence(TopologyLevel::node) == LevelConfidence::declared);
    ::fixy::check::pass(kTest, "  a contradicted SMT level that holds again is measured, then stable\n");
}

// The reservation of a process: the isolated CPUs of its affinity, or no CPU.  A
// mask narrower than the host is no reservation, and neither is a CPU that has no
// tick and is not isolated.
void test_reserved_cpus_of_an_affinity() {
    ShapeTree const shared_tree{};
    Topology const shared = probe_smt_host(shared_tree);
    CRUCIBLE_TEST_ASSERT(kTest, reserved_cpus_of(shared, mask("0-7")).is_empty());
    CRUCIBLE_TEST_ASSERT(kTest, reserved_cpus_of(shared, mask("0-11")).is_empty());
    // The cpuset of a container, whose processes share it.
    CRUCIBLE_TEST_ASSERT(kTest, reserved_cpus_of(shared, mask("2-5")).is_empty());
    // A taskset, which binds a program and keeps no other one away.
    CRUCIBLE_TEST_ASSERT(kTest, reserved_cpus_of(shared, mask("1-3,5")).is_empty());
    // One core of a batch job, which can start many ranks in its mask.
    CRUCIBLE_TEST_ASSERT(kTest, reserved_cpus_of(shared, mask("0,4")).is_empty());
    ShapeTree const kept_tree{};
    kept_tree.write("devices/system/cpu/isolated", "6");
    kept_tree.write("devices/system/cpu/nohz_full", "3,6");
    Topology const kept = probe_smt_host(kept_tree);
    CRUCIBLE_TEST_ASSERT(kTest, kept.nohz_full_cpus() == mask("3,6"));
    CRUCIBLE_TEST_ASSERT(kTest, reserved_cpus_of(kept, mask("0-7")) == mask("6"));
    CRUCIBLE_TEST_ASSERT(kTest, reserved_cpus_of(kept, mask("0-5")).is_empty());
    ::fixy::check::pass(kTest, "  a process reserves its isolated CPUs, and no mask narrower than the host\n");
}

// The reservations beside a fence around CPU 3 and CPU 7 of the tree: each
// process outside it has the mask of the other CPUs and reserves none, and a
// process inside reserves the CPUs of its mask.
void expect_reservations_of_a_fence(ShapeTree const& tree) {
    Topology const topo = probe_smt_host(tree);
    CRUCIBLE_TEST_ASSERT(kTest, topo.isolated_cpus() == mask("3,7"));
    CRUCIBLE_TEST_ASSERT(kTest, reserved_cpus_of(topo, mask("0-2,4-6")).is_empty());
    CRUCIBLE_TEST_ASSERT(kTest, reserved_cpus_of(topo, mask("3,7")) == mask("3,7"));
    CRUCIBLE_TEST_ASSERT(kTest, reserved_cpus_of(topo, mask("7")) == mask("7"));
}

// A fence of isolated CPUs for a few programs: a partition of a cpuset, which the
// root of the cgroups lists, or a list of the command line.
void test_reserved_cpus_beside_a_fence() {
    ShapeTree const partition{};
    partition.write("fs/cgroup/cpuset.cpus.isolated", "3,7");
    expect_reservations_of_a_fence(partition);
    ShapeTree const command_line{};
    command_line.write("devices/system/cpu/isolated", "3,7");
    command_line.write("devices/system/cpu/nohz_full", "3,7");
    expect_reservations_of_a_fence(command_line);
    ::fixy::check::pass(kTest, "  a process outside a fence reserves no CPU, and one inside reserves its mask\n");
}

// The L3 group of a CPU, and none for a CPU in no L3 group.
void test_l3_group_of_a_cpu() {
    ShapeTree const tree{};
    Topology const topo = probe_smt_host(tree);
    CRUCIBLE_TEST_ASSERT(kTest, l3_group_of(topo, CpuIndex{5}) == ::fixy::some(mask("0-7")));
    CRUCIBLE_TEST_ASSERT(kTest, l3_group_of(topo, CpuIndex{9}).is_none());
    ::fixy::check::pass(kTest, "  a CPU belongs to its L3 group, and a CPU outside each group to none\n");
}

// The CPUs near a CPU of a host whose L3 groups are one SMT pair each: a group of
// one core gives way to the node, and a node of one core to each allowed CPU.
// When a calibration contradicts the pairs, the two CPUs are two cores, and the
// group stays.
void test_nearby_cpus_past_a_group_of_one_core() {
    HostTrust const declared = HostTrust::of_declaration(SmtDeclaration::trusted);
    ShapeTree const tree{};
    for (std::uint32_t core = 0; core < 4; ++core) {
        PlantText const pair = ShapeTree::pair(core, core + 4);
        for (std::uint32_t const cpu : ::fixy::FixedArray<std::uint32_t, 2>{core, core + 4}) {
            tree.cpu(cpu, 0, core, pair.view());
            tree.cache(cpu, 0, 3, "Unified", "32768K", pair.view());
        }
    }
    tree.node(0, "0-2,4-6", "10 20");
    tree.node(1, "3,7", "20 10");
    Topology const topo = probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, nearby_cpus_of(topo, declared, CpuIndex{0}, mask("0-7")) == mask("0-2,4-6"));
    CRUCIBLE_TEST_ASSERT(kTest, nearby_cpus_of(topo, declared, CpuIndex{0}, mask("0,3-4,7")) == mask("0,3-4,7"));
    CRUCIBLE_TEST_ASSERT(kTest, nearby_cpus_of(topo, declared, CpuIndex{7}, mask("0-7")) == mask("0-7"));
    // An allowed mask of one core has no second core, so it gives that core.
    CRUCIBLE_TEST_ASSERT(kTest, nearby_cpus_of(topo, declared, CpuIndex{0}, mask("0,4")) == mask("0,4"));
    LevelTrust const no_pairs =
        LevelTrust::of_declaration(SmtDeclaration::trusted).with(TopologyLevel::sibling, LevelConfidence::contradicted);
    HostTrust const contradicted = measured_on(no_pairs, topo.online_cpus());
    CRUCIBLE_TEST_ASSERT(kTest, nearby_cpus_of(topo, contradicted, CpuIndex{0}, mask("0-7")) == mask("0,4"));
    ::fixy::check::pass(kTest, "  a step of one core gives way to the next step\n");
}

// The CPUs near a CPU: its L3 group while the trust holds the level, else its
// node, else each allowed CPU.  A step with no allowed CPU of a second core
// gives way to the next one.
void test_nearby_cpus_of_a_cpu() {
    HostTrust const declared = HostTrust::of_declaration(SmtDeclaration::trusted);
    ShapeTree const tree{};
    for (std::uint32_t cpu = 0; cpu < 8; ++cpu) {
        PlantText const self = ShapeTree::number(cpu);
        PlantText const group = cpu < 2 ? ShapeTree::range(0, 1) : ShapeTree::range(2, 3);
        tree.cpu(cpu, 0, cpu, self.view());
        tree.cache(cpu, 0, 3, "Unified", "32768K", cpu < 4 ? group.view() : self.view());
    }
    tree.node(0, "0-3", "10 20");
    tree.node(1, "4-7", "20 10");
    Topology const topo = probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, nearby_cpus_of(topo, declared, CpuIndex{0}, mask("0-7")) == mask("0-1"));
    CRUCIBLE_TEST_ASSERT(kTest, nearby_cpus_of(topo, declared, CpuIndex{0}, mask("0,2-7")) == mask("0,2-3"));
    // Each CPU of the second node is an L3 group of its own, as on some guests.
    CRUCIBLE_TEST_ASSERT(kTest, nearby_cpus_of(topo, declared, CpuIndex{5}, mask("0-7")) == mask("4-7"));
    CRUCIBLE_TEST_ASSERT(kTest, nearby_cpus_of(topo, declared, CpuIndex{5}, mask("0-3,5")) == mask("0-3,5"));
    LevelTrust const no_groups = LevelTrust::of_declaration(SmtDeclaration::trusted)
                                     .with(TopologyLevel::l3_group, LevelConfidence::contradicted);
    HostTrust const contradicted = measured_on(no_groups, topo.online_cpus());
    CRUCIBLE_TEST_ASSERT(kTest, nearby_cpus_of(topo, contradicted, CpuIndex{0}, mask("0-7")) == mask("0-3"));
    ::fixy::check::pass(kTest, "  the CPUs near a CPU are its L3 group, else its node, else each allowed CPU\n");

    // Two CPUs stand in two L3 groups only when the topology names both groups and the trust holds
    // them.  The CPU 9 is no CPU of the host.
    CRUCIBLE_TEST_ASSERT(kTest, !are_in_two_l3_groups(topo, declared, CpuIndex{0}, CpuIndex{0}));
    CRUCIBLE_TEST_ASSERT(kTest, !are_in_two_l3_groups(topo, declared, CpuIndex{0}, CpuIndex{1}));
    CRUCIBLE_TEST_ASSERT(kTest, are_in_two_l3_groups(topo, declared, CpuIndex{0}, CpuIndex{2}));
    CRUCIBLE_TEST_ASSERT(kTest, are_in_two_l3_groups(topo, declared, CpuIndex{5}, CpuIndex{1}));
    CRUCIBLE_TEST_ASSERT(kTest, !are_in_two_l3_groups(topo, declared, CpuIndex{0}, CpuIndex{9}));
    CRUCIBLE_TEST_ASSERT(kTest, !are_in_two_l3_groups(topo, declared, CpuIndex{9}, CpuIndex{0}));
    CRUCIBLE_TEST_ASSERT(kTest, !are_in_two_l3_groups(topo, contradicted, CpuIndex{0}, CpuIndex{2}));
    ::fixy::check::pass(kTest, "  two CPUs stand in two L3 groups when the trust holds both\n");

    // The CPUs of the node hold the L3 group and the rest of the node.  A node with
    // no allowed CPU of a second core gives way to each allowed CPU, and so does a
    // node that the trust does not hold.
    CRUCIBLE_TEST_ASSERT(kTest, node_cpus_of(topo, declared, CpuIndex{0}, mask("0-7")) == mask("0-3"));
    CRUCIBLE_TEST_ASSERT(kTest, node_cpus_of(topo, declared, CpuIndex{0}, mask("1-2,4-7")) == mask("1-2"));
    CRUCIBLE_TEST_ASSERT(kTest, node_cpus_of(topo, declared, CpuIndex{5}, mask("0-3,5")) == mask("0-3,5"));
    LevelTrust const no_nodes =
        LevelTrust::of_declaration(SmtDeclaration::trusted).with(TopologyLevel::node, LevelConfidence::contradicted);
    CRUCIBLE_TEST_ASSERT(kTest, node_cpus_of(topo, measured_on(no_nodes, topo.online_cpus()), CpuIndex{0}, mask("0-7"))
                                    == mask("0-7"));
    ::fixy::check::pass(kTest, "  the CPUs of the node of a CPU, else each allowed CPU\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_machine_model:\n");
    test_trust_of_each_declaration();
    test_trusted_cores_follow_the_sibling_level();
    test_measure_covers_only_its_cores();
    test_drift_of_the_sibling_level();
    test_reserved_cpus_of_an_affinity();
    test_reserved_cpus_beside_a_fence();
    test_l3_group_of_a_cpu();
    test_nearby_cpus_of_a_cpu();
    test_nearby_cpus_past_a_group_of_one_core();
    ::fixy::check::pass(kTest, "test_machine_model: ALL PASSED\n");
    return 0;
}
