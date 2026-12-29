#include <crucible/observe/Health.h>

#include <cstdlib>
#include <type_traits>
#include <utility>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

namespace observe = ::crucible::observe;
namespace topology = ::crucible::topology;

int total_passed = 0;
int total_failed = 0;

#define CRUCIBLE_REQUIRE(cond)                                                                           \
    do {                                                                                                 \
        if (!(cond)) {                                                                                   \
            ::fixy::report(::fixy::Sink::Err, "  REQUIRE FAILED: {} @ {}:{}\n", ::fixy::TextView{#cond}, \
                           ::fixy::TextView{__FILE__}, __LINE__);                                        \
            ++total_failed;                                                                              \
            return;                                                                                      \
        }                                                                                                \
    } while (0)

template <typename Body>
void run_test(::fixy::TextView name, Body body) {
    ::fixy::report(::fixy::Sink::Err, "  {} ... ", name);
    int const before = total_failed;
    body();
    if (total_failed == before) {
        ++total_passed;
        ::fixy::report(::fixy::Sink::Err, "OK\n");
    } else {
        ::fixy::report(::fixy::Sink::Err, "FAILED\n");
    }
}

topology::HealthSnapshot sample_snapshot() noexcept {
    topology::HealthSnapshot snapshot{};
    snapshot.state = topology::HealthState::Suspect;
    snapshot.score = ::fixy::some(topology::HealthScore{777});
    snapshot.phi = ::fixy::some(topology::PhiMilli{1234});
    snapshot.drop_rate_ppm = ::fixy::some(std::uint32_t{456});
    snapshot.wear_used_ppm = ::fixy::some(std::uint32_t{789000});
    snapshot.sequence = 42;
    return snapshot;
}

void test_metric_ids_are_partitioned_by_peer_slot() {
    std::uint32_t const peer_3_score = observe::topology_health_metric_id(3, observe::HealthMetricSlot::Score);
    std::uint32_t const peer_4_score = observe::topology_health_metric_id(4, observe::HealthMetricSlot::Score);
    std::uint32_t const peer_3_phi = observe::topology_health_metric_id(3, observe::HealthMetricSlot::PhiMilli);

    CRUCIBLE_REQUIRE(peer_3_score != peer_4_score);
    CRUCIBLE_REQUIRE(peer_3_score != peer_3_phi);
    CRUCIBLE_REQUIRE(peer_3_score
                     == observe::pack_metric_id(observe::MetricFamily::TopologyHealth, 3,
                                                static_cast<std::uint8_t>(observe::HealthMetricSlot::Score)));
}

// Each id gives back its three fields, so no two pairs of a peer and a slot
// share an id.  The walk reads each of the 65536 peer slots with each metric
// slot.  Complexity: O(65536 * slots).
void test_metric_id_gives_back_its_fields() {
    constexpr unsigned kSlotShift = 0;
    constexpr unsigned kIndexShift = kSlotShift + observe::kMetricSlotBits;
    constexpr unsigned kFamilyShift = kIndexShift + observe::kMetricIndexBits;
    for (std::uint32_t peer = 0; peer <= ::fixy::max_of<std::uint16_t>; ++peer) {
        for (std::uint32_t slot_index = 0; slot_index < observe::kTopologyHealthObservationCount; ++slot_index) {
            std::uint32_t const id = observe::topology_health_metric_id(
                static_cast<std::uint16_t>(peer), static_cast<observe::HealthMetricSlot>(slot_index));
            CRUCIBLE_REQUIRE((id >> kFamilyShift) == static_cast<std::uint32_t>(observe::MetricFamily::TopologyHealth));
            CRUCIBLE_REQUIRE(((id >> kIndexShift) & 0xFFFFu) == peer);
            CRUCIBLE_REQUIRE(((id >> kSlotShift) & 0xFFu) == slot_index);
        }
    }
}

// Peer 256 differs from peer 0 only in the ninth bit of its index, and the id
// keeps that bit.
void test_metric_id_keeps_each_bit_of_the_peer() {
    for (std::size_t slot_index = 0; slot_index < observe::kTopologyHealthObservationCount; ++slot_index) {
        auto const slot = static_cast<observe::HealthMetricSlot>(slot_index);
        CRUCIBLE_REQUIRE(observe::topology_health_metric_id(0, slot) != observe::topology_health_metric_id(256, slot));
    }
}

// Two different pairs of a peer and a slot never share an id.  The second
// peer of each sample is the first peer with one bit changed, or a second
// random peer.  The samples come from Philox with a fixed key, so each run
// reads the same samples.
void test_random_peers_never_share_an_id() {
    constexpr std::uint64_t kSampleCount = std::uint64_t{1} << 16;
    constexpr std::uint32_t kSlotCount = observe::kTopologyHealthObservationCount;
    for (std::uint64_t offset = 0; offset < kSampleCount; ++offset) {
        ::fixy::Philox4x32::Counter const block = ::fixy::Philox4x32::generate(offset, 0x4845414C5448ull);
        std::uint32_t const word0 = *block.get(0).expect("a block holds four words");
        std::uint32_t const word1 = *block.get(1).expect("a block holds four words");
        std::uint32_t const word2 = *block.get(2).expect("a block holds four words");
        std::uint32_t const word3 = *block.get(3).expect("a block holds four words");
        auto const peer = static_cast<std::uint16_t>(word0);
        auto const flipped = static_cast<std::uint16_t>(peer ^ (1u << (word1 % 16u)));
        auto const other = static_cast<std::uint16_t>(word1 >> 16u);
        auto const slot = static_cast<observe::HealthMetricSlot>(word2 % kSlotCount);
        auto const other_slot = static_cast<observe::HealthMetricSlot>(word3 % kSlotCount);
        std::uint32_t const id = observe::topology_health_metric_id(peer, slot);
        CRUCIBLE_REQUIRE(id != observe::topology_health_metric_id(flipped, slot));
        bool const is_same_pair = peer == other && slot == other_slot;
        CRUCIBLE_REQUIRE(is_same_pair == (id == observe::topology_health_metric_id(other, other_slot)));
    }
}

void test_snapshot_maps_to_fixed_observation_batch() {
    static_assert(std::is_trivially_copyable_v<observe::TopologyHealthObservationBatch>);

    auto const batch = observe::topology_health_observations(7, sample_snapshot(), observe::ObservationSource::Keeper);

    CRUCIBLE_REQUIRE(batch.at(::fixy::index<0>()).kind == observe::ObservationKind::HealthScore);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<0>()).source == observe::ObservationSource::Keeper);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<0>()).value == 777);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<0>()).sequence == 42);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<1>()).kind == observe::ObservationKind::PhiMilli);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<1>()).value == 1234);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<2>()).kind == observe::ObservationKind::DropRatePpm);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<2>()).value == 456);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<3>()).kind == observe::ObservationKind::WearUsedPpm);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<3>()).value == 789000);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<4>()).kind == observe::ObservationKind::HealthState);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<4>()).value == std::to_underlying(topology::HealthState::Suspect));
}

// A measure with no evidence gives the worst number of its kind, so a reader of one slot
// never takes the peer for healthy.
void test_no_evidence_gives_the_worst_numbers() {
    auto const batch = observe::topology_health_observations(7, topology::HealthSnapshot{});
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<0>()).value == 0);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<1>()).value == 1000000);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<2>()).value == 1000000);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<3>()).value == 1000000);
    CRUCIBLE_REQUIRE(batch.at(::fixy::index<4>()).value == std::to_underlying(topology::HealthState::Unknown));
}

void test_publish_updates_dedicated_latest_value_sinks() {
    observe::TopologyHealthObservationSet sinks{};
    observe::TopologyHealthObservationSet::Writer writer = sinks.writer();

    observe::publish_topology_health(writer, 2, sample_snapshot(), observe::ObservationSource::Runtime);

    CRUCIBLE_REQUIRE(sinks.load(kTest, ::fixy::index<0>()).kind == observe::ObservationKind::HealthScore);
    CRUCIBLE_REQUIRE(sinks.load(kTest, ::fixy::index<1>()).kind == observe::ObservationKind::PhiMilli);
    CRUCIBLE_REQUIRE(sinks.load(kTest, ::fixy::index<2>()).kind == observe::ObservationKind::DropRatePpm);
    CRUCIBLE_REQUIRE(sinks.load(kTest, ::fixy::index<3>()).kind == observe::ObservationKind::WearUsedPpm);
    CRUCIBLE_REQUIRE(sinks.load(kTest, ::fixy::index<3>()).metric_id
                     == observe::topology_health_metric_id(2, observe::HealthMetricSlot::WearUsedPpm));
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Err, "[test_observe_health]\n");
    run_test("metric_ids_are_partitioned_by_peer_slot", test_metric_ids_are_partitioned_by_peer_slot);
    run_test("metric_id_gives_back_its_fields", test_metric_id_gives_back_its_fields);
    run_test("metric_id_keeps_each_bit_of_the_peer", test_metric_id_keeps_each_bit_of_the_peer);
    run_test("random_peers_never_share_an_id", test_random_peers_never_share_an_id);
    run_test("snapshot_maps_to_fixed_observation_batch", test_snapshot_maps_to_fixed_observation_batch);
    run_test("no_evidence_gives_the_worst_numbers", test_no_evidence_gives_the_worst_numbers);
    run_test("publish_updates_dedicated_latest_value_sinks", test_publish_updates_dedicated_latest_value_sinks);

    ::fixy::check::pass(kTest, "\n{} passed, {} failed\n", total_passed, total_failed);
    return total_failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
