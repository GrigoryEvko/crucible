#pragma once

// The confidence of the machine model in each level of the topology, and the
// doors that read the levels only as far as they hold.
//
//   LevelTrust::of_declaration(smt)  the confidence before any measure
//   trust.confidence(level)          the confidence of one level
//   trust.with(level, confidence)    the same trust with one level changed
//   trust.observe(level, observed)   the trust after a new measure of a level
//   HostTrust::of_measure(measured, smt)
//                                    the measured trust on the covered CPUs,
//                                    and the declaration on each other CPU
//   host.trust_of_core(topology, cpu)
//                                    the trust of the core of one CPU
//   trusted_siblings_of(topology, host, cpu)
//                                    the SMT siblings of the CPU that a
//                                    placement may treat as one core
//   one_cpu_of_each_trusted_core(topology, host, allowed, busy)
//                                    one CPU of each core that the trust holds
//   largest_l3_group_cores(topology, host)
//                                    the count of such cores in the largest L3
//                                    group
//   reserved_cpus_of(topology, affinity)
//                                    the isolated CPUs of the affinity, where a
//                                    pin to one CPU holds
//   l3_group_of(topology, cpu)       the CPUs of the L3 group of a CPU, or none
//   are_in_two_l3_groups(topology, host, one, other)
//                                    true when two CPUs stand in two L3 groups that
//                                    the trust holds
//   nearby_cpus_of(topology, host, cpu, allowed)
//                                    the allowed CPUs near a CPU: its L3 group,
//                                    else its node, else each allowed CPU
//   node_cpus_of(topology, host, cpu, allowed)
//                                    the allowed CPUs of the node of a CPU, else
//                                    each allowed CPU
//   nodes_of_cpus(topology, host, cpus)
//                                    the CPUs of the node of each of the CPUs
//
// Coverage
//   A calibration measures the CPUs that it can run on, such as the cores of
//   a claim.  Its trust (MeasuredTrust) names those CPUs, and it speaks only
//   for them: a core takes the measured trust when the covered CPUs hold
//   each CPU of the core, and the trust of the declaration else.  So a
//   measure of one group of a host never stands for the other groups.
//
// Levels
//   sibling   the SMT threads of one core
//   l3_group  the CPUs of one L3 cache
//   die       the CPUs of one die
//   node      the CPUs of one NUMA node
//
// Confidence
//   declared      sysfs names the level, and nothing gives a reason to doubt it
//   unconfirmed   sysfs names the level, but the host gives a reason to doubt
//                 it, such as the SMT level of a guest with shared vCPUs
//   measured      the calibration saw the level: its handoff classes separate
//   stable        a later calibration saw the measure hold again
//   contradicted  the calibration saw the level fail, such as a pair of SMT
//                 siblings that hand off a line and share no core
//   A level that is declared, measured or stable is trusted.  A placement
//   reads only a trusted level.  An SMT level that is not trusted makes each
//   CPU a core of its own, so no CPU stays idle for a sibling that shares no
//   core with it.
//
// Drift
//   Each calibration is a probe of the drift: it folds its measure of a level
//   into the kept trust (observe_confidence).  A level that held twice is
//   stable.  A level that failed is contradicted.  A contradicted level that
//   holds again is measured: the SMT pairs of a guest whose vCPUs moved onto
//   the two threads of one core start to slow each other, so a placement
//   keeps them apart again.
//
// Default
//   Bare metal, and a guest with dedicated vCPUs, declare their SMT level, and
//   a guest with shared vCPUs leaves it unconfirmed until a calibration says
//   more.  Each other level starts declared.  The one fact SmtDeclaration
//   picks the default, so both hosts take one code path.
//
// Result bits
//   A trust changes only which CPU runs a part of a call.  It changes no
//   result bit.

#include <fixy/Core.h>
#include <fixy/os/Topology.h>

#include <cstddef>
#include <cstdint>

namespace fixy::topology {

// A level of the topology (the levels).
enum class TopologyLevel : std::uint8_t {
    sibling,
    l3_group,
    die,
    node,
};
inline constexpr std::size_t topology_level_count = 4;

// The confidence in one level (the confidence).
enum class LevelConfidence : std::uint8_t {
    declared,
    unconfirmed,
    measured,
    stable,
    contradicted,
};

// The name of a level in the text of a profile and in the tail of a bench.
[[nodiscard]] constexpr TextView level_name(TopologyLevel level) noexcept {
    constexpr FixedArray<TextView, topology_level_count> names{"sibling", "l3-group", "die", "node"};
    return names.at(Index<topology_level_count>::check(static_cast<std::size_t>(level)).expect("a level of the four"));
}

// The count of the confidences of a level.
inline constexpr std::size_t level_confidence_count = 5;

// The name of a confidence in the text of a profile and in the tail of a
// bench.
[[nodiscard]] constexpr TextView confidence_name(LevelConfidence confidence) noexcept {
    constexpr FixedArray<TextView, level_confidence_count> names{"declared", "unconfirmed", "measured", "stable",
                                                                 "contradicted"};
    return names.at(
        Index<level_confidence_count>::check(static_cast<std::size_t>(confidence)).expect("a confidence of the five"));
}

// True for a confidence that a placement reads: declared, measured or stable.
[[nodiscard]] constexpr bool is_trusted(LevelConfidence confidence) noexcept {
    return confidence == LevelConfidence::declared || confidence == LevelConfidence::measured
        || confidence == LevelConfidence::stable;
}

// The confidence of a level after a new measure of it (the drift).  A
// measure gives measured when the level held, contradicted when it failed,
// and declared when the probe could not tell.  A measure that cannot tell,
// and each other value, keeps the kept confidence.
[[nodiscard]] constexpr LevelConfidence observe_confidence(LevelConfidence kept, LevelConfidence observed) noexcept {
    if (observed == LevelConfidence::contradicted) return LevelConfidence::contradicted;
    if (observed != LevelConfidence::measured) return kept;
    if (kept == LevelConfidence::measured || kept == LevelConfidence::stable) return LevelConfidence::stable;
    return LevelConfidence::measured;
}

// What the host says of its SMT level before any measure (the default).
enum class SmtDeclaration : std::uint8_t {
    trusted,
    unconfirmed,
};

// The confidence of each level of the topology.
class LevelTrust {
public:
    // The trust before any measure (the default).
    [[nodiscard]] static constexpr LevelTrust of_declaration(SmtDeclaration smt) noexcept {
        LevelTrust trust{};
        if (smt == SmtDeclaration::unconfirmed) {
            trust.levels_.set(index_of_(TopologyLevel::sibling), LevelConfidence::unconfirmed);
        }
        return trust;
    }

    [[nodiscard]] constexpr LevelConfidence confidence(TopologyLevel level) const noexcept {
        return levels_.at(index_of_(level));
    }

    [[nodiscard]] constexpr bool is_trusted(TopologyLevel level) const noexcept {
        return ::fixy::topology::is_trusted(confidence(level));
    }

    // The same trust with the confidence of one level changed.
    [[nodiscard]] constexpr LevelTrust with(TopologyLevel level, LevelConfidence confidence) const noexcept {
        LevelTrust changed = *this;
        changed.levels_.set(index_of_(level), confidence);
        return changed;
    }

    // The same trust after a new measure of one level (observe_confidence).
    [[nodiscard]] constexpr LevelTrust observe(TopologyLevel level, LevelConfidence observed) const noexcept {
        return with(level, observe_confidence(confidence(level), observed));
    }

    [[nodiscard]] friend constexpr bool operator==(LevelTrust const&, LevelTrust const&) noexcept = default;

private:
    [[nodiscard]] static constexpr Index<topology_level_count> index_of_(TopologyLevel level) noexcept {
        return Index<topology_level_count>::check(static_cast<std::size_t>(level)).expect("a level of the four");
    }

    FixedArray<LevelConfidence, topology_level_count> levels_{LevelConfidence::declared, LevelConfidence::declared,
                                                              LevelConfidence::declared, LevelConfidence::declared};
};

// A trust that a calibration measured, and the CPUs that it covered (the
// coverage).
struct MeasuredTrust {
    LevelTrust levels{};
    AffinityMask covered{};

    [[nodiscard]] friend constexpr bool operator==(MeasuredTrust const&, MeasuredTrust const&) noexcept = default;
};

// The trust of the host for each core (the coverage): the measured trust on
// each core that the covered CPUs hold whole, and the trust of the SMT
// declaration on each other core.  A host with no measure covers no CPU.
class HostTrust {
public:
    // The measured trust on the covered cores, and the declared trust on
    // each other core.  Each pair is a trust, so the constructor holds no
    // claim, and the type is a plain value and no proof.
    constexpr HostTrust(MeasuredTrust const& measured, LevelTrust declared) noexcept
        : measured_{measured}, declared_{declared} {}

    // The trust of a host with no measure: the declaration on each core.
    [[nodiscard]] static constexpr HostTrust of_declaration(SmtDeclaration smt) noexcept {
        return HostTrust{MeasuredTrust{}, LevelTrust::of_declaration(smt)};
    }

    // The measured trust on the covered cores, and the declaration on each
    // other core.
    [[nodiscard]] static constexpr HostTrust of_measure(MeasuredTrust const& measured, SmtDeclaration smt) noexcept {
        return HostTrust{measured, LevelTrust::of_declaration(smt)};
    }

    // The trust of the core of the CPU: the measured trust when the covered
    // CPUs hold the CPU and each of its SMT siblings, and the declared trust
    // else.  So the two CPUs of a pair always take one trust.  Complexity:
    // the siblings of the topology.
    [[nodiscard]] LevelTrust trust_of_core(Topology const& topology, CpuIndex cpu) const noexcept {
        using ::foundation::algebra::lattices::AffinityLattice;
        return ::foundation::algebra::lattices::mask_of_cpu(cpu).match(
            [this, &topology, cpu](AffinityMask own) noexcept {
                AffinityMask const core = AffinityLattice::join(own, topology.siblings_of(cpu));
                return AffinityLattice::difference(core, measured_.covered).is_empty() ? measured_.levels : declared_;
            },
            [this]() noexcept { return declared_; });
    }

    [[nodiscard]] constexpr MeasuredTrust measured() const noexcept { return measured_; }
    [[nodiscard]] constexpr LevelTrust declared() const noexcept { return declared_; }

    [[nodiscard]] friend constexpr bool operator==(HostTrust const&, HostTrust const&) noexcept = default;

private:
    MeasuredTrust measured_{};
    LevelTrust declared_{};
};

// The SMT siblings of the CPU that a placement may treat as one core with it:
// its siblings when the trust of its core holds the SMT level, and none else.
// Complexity: the siblings of the topology.
[[nodiscard]] inline AffinityMask trusted_siblings_of(Topology const& topology, HostTrust const& trust,
                                                      CpuIndex cpu) noexcept {
    if (!trust.trust_of_core(topology, cpu).is_trusted(TopologyLevel::sibling)) return AffinityMask{};
    return topology.siblings_of(cpu);
}

// The CPUs that the deployment keeps for single threads in the affinity (the
// reservation): the isolated CPUs of the affinity, or no CPU.  The load balance of
// the kernel moves no thread onto an isolated CPU, and a thread with a mask of
// several isolated CPUs stays where it started.  So a pin to one CPU holds there,
// and it is the only way to spread threads.  A nohz_full CPU that is not isolated
// has no periodic tick, but the kernel balances threads onto it as onto each other
// CPU, so it is no reservation.
//   An affinity that is narrower than the host is no reservation.  It tells
// where a thread can run, and not who else can run there.  A taskset, the cpuset
// of a container, the mask of a batch job and a fence around other CPUs each
// give one mask to many processes, such as the ranks of one job.  The kernel
// tells no process that it is alone in its mask.
//   A wrong reservation pins the threads of two processes to one CPU while
// others are idle.  A missed one gives a thread a wider mask, and a stage of a
// pipeline parks in place of a spin.  So each doubt gives no reservation, such as
// a list that the probe could not read.  Complexity: linear in the words of a
// mask.
[[nodiscard]] inline AffinityMask reserved_cpus_of(Topology const& topology, AffinityMask const& affinity) noexcept {
    return ::foundation::algebra::lattices::AffinityLattice::meet(affinity, topology.isolated_cpus());
}

// The CPUs of the L3 group of the CPU of the topology, or none for a CPU in no
// L3 group, such as each CPU of a guest whose sysfs names no L3 cache.
// Complexity: linear in the L3 groups.
[[nodiscard]] inline Option<AffinityMask> l3_group_of(Topology const& topology, CpuIndex cpu) noexcept {
    for (AffinityMask const& group : topology.l3_groups()) {
        if (group.holds(cpu)) return some(group);
    }
    return none;
}

// True when the two CPUs stand in two different L3 groups, and the trust of the host holds both.
// False when the topology or the trust does not tell it.  Complexity: linear in the L3 groups.
[[nodiscard]] inline bool are_in_two_l3_groups(Topology const& topology, HostTrust const& trust, CpuIndex one,
                                               CpuIndex other) noexcept {
    for (CpuIndex const cpu : FixedArray<CpuIndex, 2>{one, other}) {
        if (!trust.trust_of_core(topology, cpu).is_trusted(TopologyLevel::l3_group)) return false;
    }
    return l3_group_of(topology, one).is_some_and([&topology, other](AffinityMask const& group) noexcept {
        return !group.holds(other) && l3_group_of(topology, other).is_some();
    });
}

// True when the CPUs hold a CPU of another core than the one of cpu.  The two CPUs
// of a pair are one core as trusted_siblings_of gives them.  Complexity: the
// siblings of the CPU.
[[nodiscard]] inline bool holds_second_core(Topology const& topology, HostTrust const& trust, CpuIndex cpu,
                                            AffinityMask const& cpus) noexcept {
    using ::foundation::algebra::lattices::AffinityLattice;
    AffinityMask const core =
        AffinityLattice::join(::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{}),
                              trusted_siblings_of(topology, trust, cpu));
    return !AffinityLattice::difference(cpus, core).is_empty();
}

// The CPUs of allowed on the NUMA node of the CPU, else each allowed CPU.  The
// node counts only when the trust of the CPU holds its level and when it has an
// allowed CPU of a second core (nearby_cpus_of).  Complexity: linear in the nodes
// and in the siblings of the CPU.
[[nodiscard]] inline AffinityMask node_cpus_of(Topology const& topology, HostTrust const& trust, CpuIndex cpu,
                                               AffinityMask const& allowed) noexcept {
    if (!trust.trust_of_core(topology, cpu).is_trusted(TopologyLevel::node)) return allowed;
    for (NumaNodeId const node_id : topology.numa_node_of_cpu(cpu)) {
        AffinityMask const node =
            ::foundation::algebra::lattices::AffinityLattice::meet(topology.cores_on_node(node_id), allowed);
        if (holds_second_core(topology, trust, cpu, node)) return node;
    }
    return allowed;
}

// The CPUs of the NUMA node of each of the CPUs.  A CPU in no node, and a CPU
// whose trust does not hold the level, adds none.  Complexity: linear in the CPUs,
// times the nodes.
[[nodiscard]] inline AffinityMask nodes_of_cpus(Topology const& topology, HostTrust const& trust,
                                                AffinityMask const& cpus) noexcept {
    AffinityMask nodes{};
    for (CpuIndex const cpu : cpus) {
        if (!trust.trust_of_core(topology, cpu).is_trusted(TopologyLevel::node)) continue;
        for (NumaNodeId const node_id : topology.numa_node_of_cpu(cpu)) {
            nodes = ::foundation::algebra::lattices::AffinityLattice::join(nodes, topology.cores_on_node(node_id));
        }
    }
    return nodes;
}

// The CPUs of allowed that a thread near the CPU can share with the other
// threads of the host: the L3 group of the CPU, else its NUMA node, else each
// allowed CPU.  A step counts only when the trust of the CPU holds its level and
// when it has an allowed CPU of a second core.  Else a host with no named L3
// group, or with one group for each core, would put each such thread on the one
// core, and the threads of two processes would share it.  The last step has no
// such test, so an allowed mask of one core gives that core.  Complexity: linear
// in the L3 groups, in the nodes and in the siblings of the CPU.
[[nodiscard]] inline AffinityMask nearby_cpus_of(Topology const& topology, HostTrust const& trust, CpuIndex cpu,
                                                 AffinityMask const& allowed) noexcept {
    if (trust.trust_of_core(topology, cpu).is_trusted(TopologyLevel::l3_group)) {
        AffinityMask const group = ::foundation::algebra::lattices::AffinityLattice::meet(
            l3_group_of(topology, cpu).value_or(AffinityMask{}), allowed);
        if (holds_second_core(topology, trust, cpu, group)) return group;
    }
    return node_cpus_of(topology, trust, cpu, allowed);
}

// One CPU of each free core of the allowed CPUs: one_cpu_of_each_free_core
// on the cores whose trust holds the SMT level, and each allowed online CPU
// that busy does not hold on each other core, as a core of its own.
// Complexity: linear in the CPUs of the mask, times the siblings of a CPU.
[[nodiscard]] inline AffinityMask one_cpu_of_each_trusted_core(Topology const& topology, HostTrust const& trust,
                                                               AffinityMask const& allowed,
                                                               AffinityMask const& busy) noexcept {
    using ::foundation::algebra::lattices::AffinityLattice;
    AffinityMask untrusted{};
    for (CpuIndex const cpu : AffinityLattice::meet(allowed, topology.online_cpus())) {
        if (trust.trust_of_core(topology, cpu).is_trusted(TopologyLevel::sibling)) continue;
        untrusted = AffinityLattice::join(untrusted,
                                          ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{}));
    }
    AffinityMask const trusted = AffinityLattice::difference(allowed, untrusted);
    return AffinityLattice::join(one_cpu_of_each_free_core(topology, trusted, busy),
                                 AffinityLattice::difference(untrusted, busy));
}

// The count of the cores of the largest L3 group, by the cores that
// one_cpu_of_each_trusted_core gives, so it is the count of the threads of one
// group that a placement gives a core each.  A host whose sysfs names no L3
// group reads as one group of its online CPUs.  Complexity: linear in the CPUs
// of the L3 groups, times the siblings of a CPU.  The load of the host facts
// calls it one time, so its body is in src/fixy/os/MachineModel.cpp.
[[nodiscard]] std::size_t largest_l3_group_cores(Topology const& topology, HostTrust const& trust) noexcept;

}  // namespace fixy::topology
