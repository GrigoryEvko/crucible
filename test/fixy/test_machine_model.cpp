// The trust of fixy/os/MachineModel.h on a planted host with SMT: a trusted
// SMT level gives one CPU of each core, an SMT level that is not trusted
// makes each CPU a core of its own, and each new measure moves the level.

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

// A trusted SMT level keeps one CPU of each core, and a level that is not
// trusted keeps each CPU.
void test_trusted_cores_follow_the_sibling_level() {
    ShapeTree const tree{};
    Topology const topo = probe_smt_host(tree);
    LevelTrust const declared = LevelTrust::of_declaration(SmtDeclaration::trusted);
    LevelTrust const unconfirmed = LevelTrust::of_declaration(SmtDeclaration::unconfirmed);
    LevelTrust const contradicted = declared.with(TopologyLevel::sibling, LevelConfidence::contradicted);
    AffinityMask const all = topo.online_cpus();
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, declared, all, AffinityMask{}) == mask("0-3"));
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, unconfirmed, all, AffinityMask{}) == mask("0-7"));
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, contradicted, all, AffinityMask{}) == mask("0-7"));
    CRUCIBLE_TEST_ASSERT(kTest, trusted_siblings_of(topo, declared, CpuIndex{0}) == mask("4"));
    CRUCIBLE_TEST_ASSERT(kTest, trusted_siblings_of(topo, unconfirmed, CpuIndex{0}).is_empty());
    // A busy CPU keeps its whole core out of a trusted level, and only itself
    // out of a level that is not trusted.
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, declared, all, mask("5")) == mask("0,2-3"));
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, unconfirmed, all, mask("5")) == mask("0-4,6-7"));
    ::fixy::check::pass(kTest, "  a trusted SMT level gives one CPU of each core, and else each CPU\n");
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
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, first, all, AffinityMask{}) == mask("0-7"));
    LevelTrust const moved = first.observe(TopologyLevel::sibling, LevelConfidence::measured);
    CRUCIBLE_TEST_ASSERT(kTest, moved.confidence(TopologyLevel::sibling) == LevelConfidence::measured);
    CRUCIBLE_TEST_ASSERT(kTest, one_cpu_of_each_trusted_core(topo, moved, all, AffinityMask{}) == mask("0-3"));
    LevelTrust const held = moved.observe(TopologyLevel::sibling, LevelConfidence::measured);
    CRUCIBLE_TEST_ASSERT(kTest, held.confidence(TopologyLevel::sibling) == LevelConfidence::stable);
    CRUCIBLE_TEST_ASSERT(kTest, held.observe(TopologyLevel::sibling, LevelConfidence::declared) == held);
    CRUCIBLE_TEST_ASSERT(kTest, held.confidence(TopologyLevel::node) == LevelConfidence::declared);
    ::fixy::check::pass(kTest, "  a contradicted SMT level that holds again is measured, then stable\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_machine_model:\n");
    test_trust_of_each_declaration();
    test_trusted_cores_follow_the_sibling_level();
    test_drift_of_the_sibling_level();
    ::fixy::check::pass(kTest, "test_machine_model: ALL PASSED\n");
    return 0;
}
