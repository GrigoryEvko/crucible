#pragma once

// The confidence of the machine model in each level of the topology, and the
// doors that read the levels only as far as they hold.
//
//   LevelTrust::of_declaration(smt)  the confidence before any measure
//   trust.confidence(level)          the confidence of one level
//   trust.with(level, confidence)    the same trust with one level changed
//   trust.observe(level, observed)   the trust after a new measure of a level
//   trusted_siblings_of(topology, trust, cpu)
//                                    the SMT siblings of the CPU that a
//                                    placement may treat as one core
//   one_cpu_of_each_trusted_core(topology, trust, allowed, busy)
//                                    one CPU of each core that the trust holds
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

// The SMT siblings of the CPU that a placement may treat as one core with it:
// its siblings when the trust holds the SMT level, and none else.
// Complexity: the siblings of the topology.
[[nodiscard]] inline AffinityMask trusted_siblings_of(Topology const& topology, LevelTrust trust,
                                                      CpuIndex cpu) noexcept {
    if (!trust.is_trusted(TopologyLevel::sibling)) return AffinityMask{};
    return topology.siblings_of(cpu);
}

// One CPU of each free core of the allowed CPUs, as one_cpu_of_each_free_core
// gives, when the trust holds the SMT level.  When it does not, each allowed
// online CPU that busy does not hold is a core of its own.  Complexity:
// linear in the CPUs of the mask.
[[nodiscard]] inline AffinityMask one_cpu_of_each_trusted_core(Topology const& topology, LevelTrust trust,
                                                               AffinityMask const& allowed,
                                                               AffinityMask const& busy) noexcept {
    using ::foundation::algebra::lattices::AffinityLattice;
    if (trust.is_trusted(TopologyLevel::sibling)) return one_cpu_of_each_free_core(topology, allowed, busy);
    return AffinityLattice::difference(AffinityLattice::meet(allowed, topology.online_cpus()), busy);
}

}  // namespace fixy::topology
