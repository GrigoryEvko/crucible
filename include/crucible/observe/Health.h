#pragma once

#include <crucible/observe/Observation.h>
#include <crucible/topology/Health.h>
#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::observe {

// The slot of a health metric.  The base type has the width of the slot
// field of a packed metric id.
enum class HealthMetricSlot : std::uint8_t {
    Score = 0,
    PhiMilli = 1,
    DropRatePpm = 2,
    WearUsedPpm = 3,
    State = 4,
};

// One observation for each slot.
inline constexpr std::size_t kTopologyHealthObservationCount = 5;

using TopologyHealthObservationSet = ObservationSinks<kTopologyHealthObservationCount>;
using TopologyHealthObservationBatch = ::fixy::FixedArray<Observation, kTopologyHealthObservationCount>;

// The packed metric id of one slot of one peer: the family TopologyHealth in
// 8 bits, the peer slot in 16 bits, and the metric slot in 8 bits.  Each peer
// slot of the 16 bits has its own ids.
[[nodiscard]] constexpr std::uint32_t topology_health_metric_id(std::uint16_t peer_slot,
                                                                HealthMetricSlot slot) noexcept {
    return pack_metric_id(MetricFamily::TopologyHealth, peer_slot, static_cast<std::uint8_t>(slot));
}

// The value of a measure of the snapshot that has no evidence.  An observation holds a
// number and no Option, so such a measure gives the worst number of its kind: the
// score 0, the largest suspicion value, and the whole million of the two rates.  So
// no reader of one slot takes the peer for healthy, and the slot State tells Unknown.
inline constexpr std::uint16_t kNoEvidenceScore = 0;
inline constexpr std::uint32_t kNoEvidencePhiMilli = 1000000;
inline constexpr std::uint32_t kNoEvidencePpm = 1000000;

[[nodiscard]] constexpr TopologyHealthObservationBatch
topology_health_observations(std::uint16_t peer_slot, topology::HealthSnapshot const& snapshot,
                             ObservationSource source = ObservationSource::Runtime) noexcept {
    auto const score = snapshot.score.match([](topology::HealthScore value) noexcept { return value.raw(); },
                                            []() noexcept { return kNoEvidenceScore; });
    auto const phi = snapshot.phi.match([](topology::PhiMilli value) noexcept { return value.raw(); },
                                        []() noexcept { return kNoEvidencePhiMilli; });
    auto const ppm_of = [](::fixy::Option<std::uint32_t> rate) noexcept {
        return std::move(rate).value_or(kNoEvidencePpm);
    };
    return TopologyHealthObservationBatch{
        make_observation(ObservationKind::HealthScore, source,
                         topology_health_metric_id(peer_slot, HealthMetricSlot::Score), score, snapshot.sequence),
        make_observation(ObservationKind::PhiMilli, source,
                         topology_health_metric_id(peer_slot, HealthMetricSlot::PhiMilli), phi, snapshot.sequence),
        make_observation(ObservationKind::DropRatePpm, source,
                         topology_health_metric_id(peer_slot, HealthMetricSlot::DropRatePpm),
                         ppm_of(snapshot.drop_rate_ppm), snapshot.sequence),
        make_observation(ObservationKind::WearUsedPpm, source,
                         topology_health_metric_id(peer_slot, HealthMetricSlot::WearUsedPpm),
                         ppm_of(snapshot.wear_used_ppm), snapshot.sequence),
        make_observation(ObservationKind::HealthState, source,
                         topology_health_metric_id(peer_slot, HealthMetricSlot::State),
                         std::to_underlying(snapshot.state), snapshot.sequence),
    };
}

// Each sink is a snapshot, so a reader loads it while the writer end publishes
// into it.
inline void publish_topology_health(TopologyHealthObservationSet::Writer& sinks, std::uint16_t peer_slot,
                                    topology::HealthSnapshot const& snapshot,
                                    ObservationSource source = ObservationSource::Runtime) noexcept {
    TopologyHealthObservationBatch const observations = topology_health_observations(peer_slot, snapshot, source);
    for (::fixy::Index<kTopologyHealthObservationCount> const index : TopologyHealthObservationBatch::indices()) {
        sinks.record(index, observations.at(index));
    }
}

}  // namespace crucible::observe
