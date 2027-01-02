// The facts of the CPU map of fixy/os/Topology.h on planted sysfs trees of
// each shape of host: one L3 group with and without SMT, two groups of a
// desktop part, two groups with different L3 sizes, two L3 groups on each die,
// twelve groups on each of two nodes, a hybrid part with clusters of
// efficiency cores, a part with sub-NUMA clusters, and an aarch64 mesh of
// mixed cores.  Each test plants its tree in a scratch directory and reads it
// through Topology::probe_tree.

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/Topology.h>
#include <foundation/algebra/lattices/AffinityLattice.h>

#include "shape_tree.h"

#include <cstddef>
#include <cstdint>

namespace {

using namespace ::fixy::topology;
using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::algebra::lattices::CpuIndex;
using ::foundation::os::NumaNodeId;
using shape_tree::kTest;
using shape_tree::mask;
using shape_tree::PlantText;
using shape_tree::probe;
using shape_tree::ShapeTree;

// The count of the caches of the level and the kind of a topology.
[[nodiscard]] std::size_t count_caches(Topology const& topo, std::uint16_t level, CacheKind kind) {
    std::size_t count = 0;
    for (CacheGroup const& group : topo.cache_groups()) {
        if (group.level == CacheLevel{level} && group.kind == kind) ++count;
    }
    return count;
}

// True when the cache of the level and the kind that holds the CPU has the
// size and the CPUs.
[[nodiscard]] bool is_cache(Topology const& topo, std::uint32_t cpu, std::uint16_t level, CacheKind kind,
                            std::size_t size, ::fixy::TextView cpus) {
    return topo.cache_of(CpuIndex{cpu}, CacheLevel{level}, kind).is_some_and([size, cpus](CacheGroup const& group) {
        return group.size_bytes == size && group.cpus == mask(cpus);
    });
}

[[nodiscard]] bool is_die(Topology const& topo, std::uint32_t cpu, std::uint16_t slot) {
    return topo.die_of(CpuIndex{cpu}).is_some_and([slot](DieSlot held) { return held == DieSlot{slot}; });
}

// The traits of a planted tree, for the online CPUs of its topology.
[[nodiscard]] CoreTraits probe_traits(ShapeTree const& tree, Topology const& topo) {
    return probe_core_traits_tree(shape_tree::TreeCtx{shape_tree::eff::testing::test()}, topo, tree.root())
        .expect("the lists of the core types name CPUs of a mask");
}

[[nodiscard]] CpuTraits traits(CoreTraits const& held, std::uint32_t cpu) {
    return held.traits_of(CpuIndex{cpu}).expect("a CPU of the tree has traits");
}

// True when the two lists hold the same masks in the same order.
[[nodiscard]] bool are_same_masks(::fixy::View<AffinityMask const> left, ::fixy::View<AffinityMask const> right) {
    if (left.size() != right.size()) return false;
    std::size_t position = 0;
    for (AffinityMask const& mask : left) {
        if (mask != *right.get(position).expect("the lists have one size")) return false;
        ++position;
    }
    return true;
}

[[nodiscard]] bool are_same_caches(Topology const& left, Topology const& right) {
    if (left.cache_groups().size() != right.cache_groups().size()) return false;
    std::size_t position = 0;
    for (CacheGroup const& one : left.cache_groups()) {
        CacheGroup const& two = *right.cache_groups().get(position).expect("the lists have one size");
        bool const is_same = one.cpus == two.cpus && one.size_bytes == two.size_bytes
                          && one.line_bytes == two.line_bytes && one.level == two.level && one.kind == two.kind;
        if (!is_same) return false;
        ++position;
    }
    return true;
}

// The topology of the tree with each file of each core read, which must be the
// topology of the tree when the caches of the first core stand for the others.
void check_each_fact_when_alike(ShapeTree const& tree, Topology const& each) {
    Topology const alike = probe(tree, CoreLikeness::Alike);
    CRUCIBLE_TEST_ASSERT(kTest, are_same_caches(each, alike));
    CRUCIBLE_TEST_ASSERT(kTest, are_same_masks(each.l3_groups(), alike.l3_groups()));
    CRUCIBLE_TEST_ASSERT(kTest, are_same_masks(each.dies(), alike.dies()) && each.die_source() == alike.die_source());
    CRUCIBLE_TEST_ASSERT(kTest, are_same_masks(each.clusters(), alike.clusters()));
    CRUCIBLE_TEST_ASSERT(kTest, each.online_cpus() == alike.online_cpus() && each.source() == alike.source());
    CRUCIBLE_TEST_ASSERT(kTest, each.num_cores() == alike.num_cores() && each.level_order() == alike.level_order());
    CRUCIBLE_TEST_ASSERT(kTest, each.l1d_per_core_bytes() == alike.l1d_per_core_bytes()
                                    && each.l1i_per_core_bytes() == alike.l1i_per_core_bytes()
                                    && each.l2_per_core_bytes() == alike.l2_per_core_bytes()
                                    && each.l3_instance_bytes() == alike.l3_instance_bytes()
                                    && each.cache_line_bytes() == alike.cache_line_bytes());
    CRUCIBLE_TEST_ASSERT(kTest, each.packages().size() == alike.packages().size());
    std::size_t position = 0;
    for (Topology::Package const& one : each.packages()) {
        Topology::Package const& two = *alike.packages().get(position).expect("the lists have one size");
        CRUCIBLE_TEST_ASSERT(kTest, one.id == two.id && one.threads == two.threads && one.cores == two.cores
                                        && one.l3_groups == two.l3_groups && one.numa_nodes == two.numa_nodes);
        ++position;
    }
    for (CpuIndex const cpu : each.online_cpus()) {
        CRUCIBLE_TEST_ASSERT(kTest, each.facts_of(cpu) == alike.facts_of(cpu));
        CRUCIBLE_TEST_ASSERT(kTest, each.siblings_of(cpu) == alike.siblings_of(cpu));
        CRUCIBLE_TEST_ASSERT(kTest, each.die_of(cpu) == alike.die_of(cpu));
    }
}

constexpr std::size_t kKiB = 1024;
constexpr std::size_t kMiB = 1024 * 1024;

// The L1 and L2 caches of one core of the CPUs of shared, with the sizes of a
// small core.
void plant_core_caches(ShapeTree const& tree, std::uint32_t cpu, ::fixy::TextView shared) {
    tree.cache(cpu, 0, 1, "Data", "32K", shared);
    tree.cache(cpu, 1, 1, "Instruction", "32K", shared);
    tree.cache(cpu, 2, 2, "Unified", "1024K", shared);
}

// One L3 group of 8 cores with no SMT, and the pages of the host: one cache of
// each level for each core, one L3, no die list and no cluster.
void test_one_group_without_smt() {
    ShapeTree const tree{};
    for (std::uint32_t cpu = 0; cpu < 8; ++cpu) {
        PlantText const self = ShapeTree::number(cpu);
        tree.cpu(cpu, 0, cpu, self.view());
        plant_core_caches(tree, cpu, self.view());
        tree.cache(cpu, 3, 3, "Unified", "32768K", "0-7");
    }
    tree.node(0, "0-7", "10");
    tree.write("kernel/mm/transparent_hugepage/enabled", "always [madvise] never");
    tree.make_directory("kernel/mm/hugepages/hugepages-1048576kB");
    tree.make_directory("kernel/mm/hugepages/hugepages-2048kB");
    tree.make_directory("kernel/mm/hugepages/not-a-size");

    Topology const topo = probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, topo.source() == Topology::Source::Sysfs);
    CRUCIBLE_TEST_ASSERT(kTest, topo.cache_groups().size() == 25);
    CRUCIBLE_TEST_ASSERT(kTest,
                         count_caches(topo, 1, CacheKind::Data) == 8 && count_caches(topo, 2, CacheKind::Unified) == 8);
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 3, 2, CacheKind::Unified, 1024 * kKiB, "3"));
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 3, 3, CacheKind::Unified, 32 * kMiB, "0-7"));
    // A unified cache answers for the data kind.
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 5, 3, CacheKind::Data, 32 * kMiB, "0-7"));
    CRUCIBLE_TEST_ASSERT(kTest, topo.l1d_per_core_bytes() == 32 * kKiB && topo.l3_instance_bytes() == 32 * kMiB);
    CRUCIBLE_TEST_ASSERT(kTest, topo.die_source() == DieSource::L3Groups && topo.dies().size() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, is_die(topo, 7, 0) && topo.clusters().size() == 0);
    CoreTraits const held = probe_traits(tree, topo);
    CRUCIBLE_TEST_ASSERT(kTest, traits(held, 0).core_type() == CoreType::Uniform);
    CRUCIBLE_TEST_ASSERT(kTest, traits(held, 0).capacity().is_none() && traits(held, 0).preferred_rank().is_none());
    CRUCIBLE_TEST_ASSERT(kTest, held.traits_of(CpuIndex{8}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, topo.present_cpus() == topo.online_cpus());
    CRUCIBLE_TEST_ASSERT(kTest, topo.thp_mode()
                                    == ::fixy::Option<::fixy::pages::ThpMode>::some(::fixy::pages::ThpMode::madvise));
    CRUCIBLE_TEST_ASSERT(kTest, topo.hugepage_2mb_available());
    CRUCIBLE_TEST_ASSERT(kTest, topo.huge_page_sizes().size() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, *topo.huge_page_sizes().get(0).expect("two sizes") == 2 * kMiB);
    CRUCIBLE_TEST_ASSERT(kTest, *topo.huge_page_sizes().get(1).expect("two sizes") == 1024 * kMiB);
    check_each_fact_when_alike(tree, topo);
    ::fixy::check::pass(kTest, "  one L3 group of 8 cores with no SMT gives a cache of each level for each core\n");
}

// The same group with SMT: CPU k and CPU k + 8 share a core and its L1 and L2.
// CPU 15 is offline, so it is present and not online.
void test_one_group_with_smt() {
    ShapeTree const tree{};
    for (std::uint32_t core = 0; core < 8; ++core) {
        PlantText const pair = ShapeTree::pair(core, core + 8);
        for (std::uint32_t const cpu : ::fixy::FixedArray<std::uint32_t, 2>{core, core + 8}) {
            tree.cpu(cpu, 0, core, pair.view());
            plant_core_caches(tree, cpu, pair.view());
            tree.cache(cpu, 3, 3, "Unified", "32768K", "0-15");
        }
    }
    tree.cpu_file(15, "online", "0");
    tree.write("devices/system/cpu/present", "0-15");
    tree.node(0, "0-14", "10");
    tree.write("kernel/mm/transparent_hugepage/enabled", "always madvise never");

    Topology const topo = probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, topo.num_smt_threads() == 15 && topo.num_cores() == 8);
    CRUCIBLE_TEST_ASSERT(kTest, topo.thp_mode().is_none() && !topo.hugepage_2mb_available());
    CRUCIBLE_TEST_ASSERT(kTest, count_caches(topo, 2, CacheKind::Unified) == 8);
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 9, 2, CacheKind::Unified, 1024 * kKiB, "1,9"));
    // The list of a cache keeps only the online CPUs.
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 7, 1, CacheKind::Data, 32 * kKiB, "7"));
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 0, 3, CacheKind::Unified, 32 * kMiB, "0-14"));
    CRUCIBLE_TEST_ASSERT(kTest, topo.present_cpus() == mask("0-15") && topo.online_cpus() == mask("0-14"));
    check_each_fact_when_alike(tree, topo);
    ::fixy::check::pass(kTest, "  one L3 group with SMT shares the L1 and the L2 of each core between its siblings\n");
}

// A desktop part of two dies of 8 cores, each die one L3 group, with the given
// L3 size of each die.
void plant_desktop(ShapeTree const& tree, ::fixy::TextView first_l3, ::fixy::TextView second_l3) {
    for (std::uint32_t cpu = 0; cpu < 16; ++cpu) {
        PlantText const self = ShapeTree::number(cpu);
        bool const is_first_die = cpu < 8;
        tree.cpu(cpu, 0, cpu, self.view());
        plant_core_caches(tree, cpu, self.view());
        ::fixy::TextView const die = is_first_die ? ::fixy::TextView{"0-7"} : ::fixy::TextView{"8-15"};
        tree.cache(cpu, 3, 3, "Unified", is_first_die ? first_l3 : second_l3, die);
        tree.topology_file(cpu, "die_cpus_list", die);
    }
    tree.node(0, "0-15", "10");
}

void test_two_groups_of_a_desktop_part() {
    ShapeTree const tree{};
    plant_desktop(tree, "32768K", "32768K");
    Topology const topo = probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, topo.l3_groups().size() == 2 && topo.dies().size() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, topo.die_source() == DieSource::Sysfs);
    CRUCIBLE_TEST_ASSERT(kTest, is_die(topo, 3, 0) && is_die(topo, 9, 1));
    CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{1}, CpuIndex{9}) == CpuDistance::Node);
    ::fixy::check::pass(kTest, "  a desktop part of two dies gives two dies and two L3 groups\n");
}

// Stacked cache on one die: each L3 group keeps its own size, and the scalar
// size is the size of the group of the first CPU.
void test_two_groups_with_different_l3_sizes() {
    ShapeTree const tree{};
    plant_desktop(tree, "98304K", "32768K");
    Topology const topo = probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 2, 3, CacheKind::Unified, 96 * kMiB, "0-7"));
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 12, 3, CacheKind::Unified, 32 * kMiB, "8-15"));
    CRUCIBLE_TEST_ASSERT(kTest, topo.l3_instance_bytes() == 96 * kMiB);
    check_each_fact_when_alike(tree, topo);
    ::fixy::check::pass(kTest, "  two L3 groups of different sizes keep each size\n");
}

// A part with efficiency cores alone: one type of core, and each four of them
// share one L2.  A caller that calls these cores alike is wrong, and the probe
// sees it at the first CPU and reads the caches of each core.
void test_cores_that_share_an_l2_are_not_alike() {
    ShapeTree const tree{};
    for (std::uint32_t cpu = 0; cpu < 8; ++cpu) {
        PlantText const self = ShapeTree::number(cpu);
        std::uint32_t const first = cpu - cpu % 4;
        PlantText const module = ShapeTree::range(first, first + 3);
        tree.cpu(cpu, 0, cpu, self.view());
        tree.cache(cpu, 0, 1, "Data", "32K", self.view());
        tree.cache(cpu, 1, 1, "Instruction", "64K", self.view());
        tree.cache(cpu, 2, 2, "Unified", "4096K", module.view());
        tree.cache(cpu, 3, 3, "Unified", "98304K", "0-7");
    }
    tree.node(0, "0-7", "10");
    Topology const topo = probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, count_caches(topo, 2, CacheKind::Unified) == 2);
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 6, 2, CacheKind::Unified, 4 * kMiB, "4-7"));
    check_each_fact_when_alike(tree, topo);
    ::fixy::check::pass(kTest, "  four cores that share an L2 keep it, also when the caller calls them alike\n");
}

// A part with two L3 groups of 4 cores on each of two dies, and the preferred
// rank of each core from the ranking of the AMD driver.
void test_two_l3_groups_on_each_die() {
    ShapeTree const tree{};
    for (std::uint32_t cpu = 0; cpu < 16; ++cpu) {
        PlantText const self = ShapeTree::number(cpu);
        std::uint32_t const group = cpu / 4;
        PlantText const l3 = ShapeTree::range(group * 4, group * 4 + 3);
        tree.cpu(cpu, 0, cpu, self.view());
        plant_core_caches(tree, cpu, self.view());
        tree.cache(cpu, 3, 3, "Unified", "16384K", l3.view());
        tree.topology_file(cpu, "die_cpus_list", cpu < 8 ? ::fixy::TextView{"0-7"} : ::fixy::TextView{"8-15"});
        tree.cpu_file(cpu, "cpufreq/amd_pstate_prefcore_ranking",
                      cpu % 4 == 0 ? ::fixy::TextView{"231"} : ::fixy::TextView{"196"});
    }
    tree.node(0, "0-15", "10");
    Topology const topo = probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, topo.l3_groups().size() == 4 && topo.dies().size() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, *topo.dies().get(0).expect("two dies") == mask("0-7"));
    CRUCIBLE_TEST_ASSERT(kTest, is_die(topo, 5, 0) && is_die(topo, 9, 1));
    CoreTraits const held = probe_traits(tree, topo);
    CRUCIBLE_TEST_ASSERT(kTest, traits(held, 4).preferred_rank().is_some_and(
                                    [](PreferredRank rank) { return rank == PreferredRank{231}; }));
    CRUCIBLE_TEST_ASSERT(kTest, traits(held, 5).preferred_rank().is_some_and(
                                    [](PreferredRank rank) { return rank == PreferredRank{196}; }));
    check_each_fact_when_alike(tree, topo);
    ::fixy::check::pass(kTest,
                        "  two L3 groups on each die give four groups in two dies, with the rank of each core\n");
}

// Two packages of 12 L3 groups of 2 cores, one node for each package.
void test_twelve_groups_on_each_of_two_nodes() {
    ShapeTree const tree{};
    for (std::uint32_t cpu = 0; cpu < 48; ++cpu) {
        PlantText const self = ShapeTree::number(cpu);
        std::uint32_t const first = cpu - cpu % 2;
        PlantText const pair = ShapeTree::range(first, first + 1);
        tree.cpu(cpu, cpu / 24, cpu % 24, self.view());
        plant_core_caches(tree, cpu, self.view());
        tree.cache(cpu, 3, 3, "Unified", "32768K", pair.view());
        tree.topology_file(cpu, "die_cpus_list", pair.view());
    }
    tree.node(0, "0-23", "10 32");
    tree.node(1, "24-47", "32 10");
    Topology const topo = probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, topo.l3_groups().size() == 24 && topo.dies().size() == 24);
    CRUCIBLE_TEST_ASSERT(kTest, topo.packages().size() == 2);
    for (Topology::Package const& package : topo.packages()) {
        CRUCIBLE_TEST_ASSERT(kTest, package.l3_groups == 12 && package.cores == 24 && package.numa_nodes == 1);
    }
    CRUCIBLE_TEST_ASSERT(kTest, topo.numa_distance(NumaNodeId::constant<0>(), NumaNodeId::constant<1>())
                                    .is_some_and([](NumaDistance distance) { return distance == NumaDistance{32}; }));
    CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{0}, CpuIndex{30}) == CpuDistance::Remote);
    check_each_fact_when_alike(tree, topo);
    ::fixy::check::pass(kTest, "  twelve L3 groups on each of two nodes give 24 groups in two packages\n");
}

// A hybrid part: 4 performance cores with SMT (CPUs 2k and 2k + 1), each a
// cluster of its own with its own L2, and 8 efficiency cores (CPUs 8 to 15) in
// two clusters of 4 that share an L2.  The core PMUs list the two types.
void test_hybrid_part_with_clusters_of_efficiency_cores() {
    ShapeTree const tree{};
    for (std::uint32_t cpu = 0; cpu < 8; ++cpu) {
        std::uint32_t const first = cpu - cpu % 2;
        PlantText const pair = ShapeTree::range(first, first + 1);
        tree.cpu(cpu, 0, cpu / 2, pair.view());
        tree.cache(cpu, 0, 1, "Data", "48K", pair.view());
        tree.cache(cpu, 1, 1, "Instruction", "32K", pair.view());
        tree.cache(cpu, 2, 2, "Unified", "1280K", pair.view());
        tree.cache(cpu, 3, 3, "Unified", "30720K", "0-15");
        PlantText const cluster_id = ShapeTree::number(cpu / 2);
        tree.topology_file(cpu, "cluster_id", cluster_id.view());
        tree.topology_file(cpu, "cluster_cpus_list", pair.view());
    }
    for (std::uint32_t cpu = 8; cpu < 16; ++cpu) {
        PlantText const self = ShapeTree::number(cpu);
        std::uint32_t const first = cpu - cpu % 4;
        PlantText const cluster = ShapeTree::range(first, first + 3);
        tree.cpu(cpu, 0, cpu, self.view());
        tree.cache(cpu, 0, 1, "Data", "32K", self.view());
        tree.cache(cpu, 1, 1, "Instruction", "64K", self.view());
        tree.cache(cpu, 2, 2, "Unified", "2048K", cluster.view());
        tree.cache(cpu, 3, 3, "Unified", "30720K", "0-15");
        PlantText const cluster_id = ShapeTree::number(first);
        tree.topology_file(cpu, "cluster_id", cluster_id.view());
        tree.topology_file(cpu, "cluster_cpus_list", cluster.view());
    }
    tree.write("devices/cpu_core/cpus", "0-7");
    tree.write("devices/cpu_atom/cpus", "8-15");
    tree.node(0, "0-15", "10");
    Topology const topo = probe(tree);
    CoreTraits const held = probe_traits(tree, topo);
    CRUCIBLE_TEST_ASSERT(kTest, traits(held, 3).core_type() == CoreType::Performance);
    CRUCIBLE_TEST_ASSERT(kTest, traits(held, 9).core_type() == CoreType::Efficiency);
    CRUCIBLE_TEST_ASSERT(kTest, topo.clusters().size() == 6);
    CRUCIBLE_TEST_ASSERT(kTest, *topo.clusters().get(5).expect("six clusters") == mask("12-15"));
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 9, 2, CacheKind::Unified, 2048 * kKiB, "8-11"));
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 0, 1, CacheKind::Data, 48 * kKiB, "0-1"));
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 8, 1, CacheKind::Data, 32 * kKiB, "8"));
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 8, 1, CacheKind::Instruction, 64 * kKiB, "8"));
    ::fixy::check::pass(kTest,
                        "  a hybrid part gives the type of each core and the clusters of its efficiency cores\n");
}

// Sub-NUMA clusters: one L3 of the socket spans two nodes, so the level order
// puts the node first.
void test_sub_numa_clusters() {
    ShapeTree const tree{};
    for (std::uint32_t cpu = 0; cpu < 8; ++cpu) {
        PlantText const self = ShapeTree::number(cpu);
        tree.cpu(cpu, 0, cpu, self.view());
        plant_core_caches(tree, cpu, self.view());
        tree.cache(cpu, 3, 3, "Unified", "61440K", "0-7");
        tree.topology_file(cpu, "die_cpus_list", "0-7");
    }
    tree.node(0, "0-3", "10 11");
    tree.node(1, "4-7", "11 10");
    Topology const topo = probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, topo.level_order() == LevelOrder::NodeInL3);
    CRUCIBLE_TEST_ASSERT(kTest, topo.l3_groups().size() == 1 && topo.numa_nodes() == 2 && topo.dies().size() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{1}, CpuIndex{2}) == CpuDistance::Node);
    CRUCIBLE_TEST_ASSERT(kTest, topo.distance_of(CpuIndex{1}, CpuIndex{6}) == CpuDistance::L3Group);
    check_each_fact_when_alike(tree, topo);
    ::fixy::check::pass(kTest, "  sub-NUMA clusters put the node before the L3 group\n");
}

// An aarch64 mesh: two clusters of 4 cores with a shared L2 each, one L3, the
// capacity of each core, and the preferred rank from CPPC.
void test_aarch64_mesh_of_mixed_cores() {
    ShapeTree const tree{};
    for (std::uint32_t cpu = 0; cpu < 8; ++cpu) {
        PlantText const self = ShapeTree::number(cpu);
        bool const is_big = cpu < 4;
        ::fixy::TextView const cluster = is_big ? ::fixy::TextView{"0-3"} : ::fixy::TextView{"4-7"};
        tree.cpu(cpu, 0, cpu, self.view());
        tree.cache(cpu, 0, 1, "Data", "64K", self.view());
        tree.cache(cpu, 1, 1, "Instruction", "64K", self.view());
        tree.cache(cpu, 2, 2, "Unified", is_big ? ::fixy::TextView{"2048K"} : ::fixy::TextView{"512K"}, cluster);
        tree.cache(cpu, 3, 3, "Unified", "8192K", "0-7");
        tree.topology_file(cpu, "cluster_id", is_big ? ::fixy::TextView{"0"} : ::fixy::TextView{"1"});
        tree.topology_file(cpu, "cluster_cpus_list", cluster);
        tree.cpu_file(cpu, "cpu_capacity", is_big ? ::fixy::TextView{"1024"} : ::fixy::TextView{"512"});
        tree.cpu_file(cpu, "acpi_cppc/highest_perf", is_big ? ::fixy::TextView{"255"} : ::fixy::TextView{"160"});
    }
    tree.node(0, "0-7", "10");
    Topology const topo = probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, topo.clusters().size() == 2 && topo.l3_groups().size() == 1);
    CoreTraits const held = probe_traits(tree, topo);
    CRUCIBLE_TEST_ASSERT(kTest, traits(held, 1).capacity().is_some_and(
                                    [](CpuCapacity capacity) { return capacity == CpuCapacity{1024}; }));
    CRUCIBLE_TEST_ASSERT(kTest, traits(held, 6).capacity().is_some_and(
                                    [](CpuCapacity capacity) { return capacity == CpuCapacity{512}; }));
    CRUCIBLE_TEST_ASSERT(kTest, traits(held, 6).preferred_rank().is_some_and(
                                    [](PreferredRank rank) { return rank == PreferredRank{160}; }));
    CRUCIBLE_TEST_ASSERT(kTest, traits(held, 6).core_type() == CoreType::Uniform);
    CRUCIBLE_TEST_ASSERT(kTest, is_cache(topo, 5, 2, CacheKind::Unified, 512 * kKiB, "4-7"));
    ::fixy::check::pass(kTest, "  an aarch64 mesh gives the capacity, the rank and the cluster of each core\n");
}

// A die list that names a CPU past the capacity of a mask refuses the tree,
// as each other list does.
void test_die_list_past_the_capacity_refuses_the_tree() {
    ShapeTree const tree{};
    tree.cpu(0, 0, 0, "0");
    tree.topology_file(0, "die_cpus_list", "0,5000");
    tree.node(0, "0", "10");
    Topology const topo = probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, topo.source() == Topology::Source::CpuPastCapacity);
    ::fixy::check::pass(kTest, "  a die list past the capacity of a mask refuses the tree\n");
}

// A list of core types that names a CPU past the capacity of a mask refuses the
// traits, and the refusal names that CPU.  The topology reads none of the two
// lists, so it gives its facts.
void test_core_types_past_the_capacity_refuse_the_traits() {
    for (::fixy::TextView const list : ::fixy::FixedArray<::fixy::TextView, 2>{
             ::fixy::TextView{"devices/cpu_core/cpus"}, ::fixy::TextView{"devices/cpu_atom/cpus"}}) {
        ShapeTree const tree{};
        tree.cpu(0, 0, 0, "0");
        tree.node(0, "0", "10");
        tree.write(list, "0,5000");
        Topology const topo = probe(tree);
        CRUCIBLE_TEST_ASSERT(kTest, topo.source() == Topology::Source::Sysfs);
        CRUCIBLE_TEST_ASSERT(
            kTest, probe_core_traits_tree(shape_tree::TreeCtx{shape_tree::eff::testing::test()}, topo, tree.root())
                       .is_err_and([](CpuPastCapacity past) noexcept {
                           return past == CpuPastCapacity{.cpu = CpuIndex{5000}};
                       }));
    }
    ::fixy::check::pass(kTest, "  a list of core types past the capacity of a mask refuses the traits\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_topology_shapes:\n");
    test_one_group_without_smt();
    test_one_group_with_smt();
    test_two_groups_of_a_desktop_part();
    test_two_groups_with_different_l3_sizes();
    test_cores_that_share_an_l2_are_not_alike();
    test_two_l3_groups_on_each_die();
    test_twelve_groups_on_each_of_two_nodes();
    test_hybrid_part_with_clusters_of_efficiency_cores();
    test_sub_numa_clusters();
    test_aarch64_mesh_of_mixed_cores();
    test_die_list_past_the_capacity_refuses_the_tree();
    test_core_types_past_the_capacity_refuse_the_traits();
    ::fixy::check::pass(kTest, "test_topology_shapes: ALL PASSED\n");
    return 0;
}
