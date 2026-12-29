#include <crucible/topology/Health.h>
#include <foundation/reflect/EnumName.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdio>
#include <string_view>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace cog = crucible::cog;
namespace eff = ::fixy;
namespace topology = crucible::topology;

static cog::CogIdentity peer(std::uint64_t lo) {
    cog::CogIdentity id{};
    id.uuid = cog::Uuid{0x113, lo};
    id.level = cog::CogLevel::L0_Atomic;
    id.kind = cog::CogKind::NicPort;
    return id;
}

static topology::HealthPolicy test_policy() {
    topology::HealthPolicy policy{};
    policy.expected_heartbeat_ns = ::fixy::mint_refined<::fixy::positive>(std::uint64_t{1000});
    policy.suspect_phi = topology::PhiMilli{2000};
    policy.quarantine_phi = topology::PhiMilli{4000};
    policy.suspect_below = topology::HealthScore{700};
    policy.quarantine_below = topology::HealthScore{350};
    policy.recovered_at_or_above = topology::HealthScore{900};
    policy.corrected_ecc_warn_delta = 4;
    policy.drop_warn_ppm = 1000;
    policy.drop_critical_ppm = 10000;
    return policy;
}

static topology::EccCounters ecc(std::uint64_t corrected, std::uint64_t uncorrected, std::uint64_t sequence) {
    topology::EccCounters counters{};
    counters.corrected.advance(corrected);
    counters.uncorrected.advance(uncorrected);
    counters.sequence = sequence;
    return counters;
}

static topology::DropCounters drops(std::uint64_t packets, std::uint64_t dropped, std::uint64_t sequence) {
    topology::DropCounters counters{};
    counters.rx_packets.advance(packets);
    counters.rx_dropped.advance(dropped);
    counters.sequence = sequence;
    return counters;
}

// The source of the positions of the samples of one test.
static ::fixy::SequenceSource& advance_to(::fixy::SequenceSource& sequences, std::uint64_t target) {
    while (sequences.stamp().position() < target)
        static_cast<void>(sequences.advance());
    return sequences;
}

// Feeds peer one good sample of each source, with the positions from first on, and a
// second one of each counter.  The heartbeats are at 1000 and 2000 ns.
template <class Scorer>
static void feed_good_samples(Scorer& scorer, cog::CogIdentity const& target, std::uint64_t first) {
    eff::BgDrainCtx const bg{::foundation::effects::testing::bg()};
    CRUCIBLE_TEST_ASSERT(kTest, scorer.record_heartbeat(bg, target, 1000, first));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.record_heartbeat(bg, target, 2000, first));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_thermal(bg, target,
                                     topology::ThermalSample{.temperature_millicelsius = 40000, .sequence = first}));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_ecc(bg, target, ecc(0, 0, first)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_ecc(bg, target, ecc(0, 0, first + 1)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_drops(bg, target, drops(100000, 0, first + 1)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_drops(bg, target, drops(200000, 0, first + 2)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_wear(bg, target, topology::WearSample{.used_ppm = 1000, .sequence = first + 3}));
}

// The score of a snapshot whose evidence is whole.
static std::uint16_t score_of(::fixy::Stale<topology::HealthSnapshot> const& graded) {
    return ::fixy::Option<topology::HealthScore>{graded.peek().score}.expect("the evidence is whole").raw();
}

// The suspicion value of a snapshot of a peer that gave a heartbeat.
static topology::PhiMilli phi_of(::fixy::Stale<topology::HealthSnapshot> const& graded) {
    return ::fixy::Option<topology::PhiMilli>{graded.peek().phi}.expect("the peer gave a heartbeat");
}

// The log spelling of both enums comes from reflection.
static void test_name_accessors() {
    static_assert(::fixy::enum_name_text(topology::HealthState::Quarantined) == "Quarantined");
    static_assert(::fixy::enum_name_text(topology::HealthIssue::DropRateCritical) == "DropRateCritical");
    ::fixy::check::pass(kTest, "  test_name_accessors:              PASSED\n");
}

static void test_healthy_snapshot_is_stale_wrapped() {
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 4, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    auto const p = peer(1);
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.record_heartbeat(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, 1000, 1));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.record_heartbeat(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, 2000, 2));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_thermal(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p,
                                                      topology::ThermalSample{
                                                          .temperature_millicelsius = 45000,
                                                          .clock_degraded_pct = 0,
                                                          .sequence = 3,
                                                      }));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(0, 0, 2)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(0, 0, 4)));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_drops(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, drops(100000, 0, 4)));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_drops(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, drops(200000, 0, 5)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_wear(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p,
                                                   topology::WearSample{.used_ppm = 100000, .sequence = 6}));

    ::fixy::SequenceSource sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    auto snapshot = scorer.compute(p, 2500, advance_to(sequences, 7));
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.peek().state == topology::HealthState::Healthy);
    CRUCIBLE_TEST_ASSERT(kTest, score_of(snapshot) > 900);
    CRUCIBLE_TEST_ASSERT(kTest, phi_of(snapshot) < test_policy().suspect_phi);
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.peek().issues.none() && snapshot.peek().missing.none());
    // The oldest sample in use is the temperature, at the position 3.
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.staleness().value == 4);
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.peek().sequence == 7);
    auto current = scorer.current(p, advance_to(sequences, 9));
    CRUCIBLE_TEST_ASSERT(kTest, current.peek().state == topology::HealthState::Healthy);
    CRUCIBLE_TEST_ASSERT(kTest, current.staleness().value == 6);
    ::fixy::check::pass(kTest, "  test_healthy_snapshot_is_stale_wrapped: PASSED\n");
}

static void test_phi_delay_drives_suspect_state() {
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 2, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    auto const p = peer(2);
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.record_heartbeat(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, 1000, 1));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.record_heartbeat(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, 2000, 2));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_thermal(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p,
                                     topology::ThermalSample{.temperature_millicelsius = 40000, .sequence = 3}));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(0, 0, 4)));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_drops(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, drops(100000, 0, 5)));

    ::fixy::SequenceSource sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    auto snapshot = scorer.compute(p, 7000, advance_to(sequences, 6));
    CRUCIBLE_TEST_ASSERT(kTest, phi_of(snapshot) >= test_policy().suspect_phi);
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.peek().state == topology::HealthState::Suspect
                                    || snapshot.peek().state == topology::HealthState::Quarantined);
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.peek().issues.test(topology::HealthIssue::PhiSuspect)
                                    || snapshot.peek().issues.test(topology::HealthIssue::PhiQuarantine));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.transition_event_count() == 1);
    // The late heartbeat is evidence of its own, so the state needs no other sample.
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.peek().score.is_none());
    CRUCIBLE_TEST_ASSERT(kTest, scorer.transition_events().get(0).expect("the scorer recorded one transition")->from
                                    == topology::HealthState::Unknown);
    ::fixy::check::pass(kTest, "  test_phi_delay_drives_suspect_state: PASSED\n");
}

static void test_thermal_ecc_and_drops_degrade_score() {
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 2, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    auto const p = peer(3);
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.record_heartbeat(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, 1000, 1));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.record_heartbeat(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, 2000, 2));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_thermal(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p,
                                                      topology::ThermalSample{
                                                          .temperature_millicelsius = 82000,
                                                          .clock_degraded_pct = 12,
                                                          .sequence = 3,
                                                      }));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(0, 0, 4)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(8, 0, 5)));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_drops(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, drops(100000, 0, 6)));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_drops(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, drops(200000, 1200, 7)));
    // The device of this peer has no wear sensor.
    topology::HealthSources sources = topology::each_health_source();
    sources.unset(topology::HealthSource::Wear);
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.declare_sources(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, sources));

    ::fixy::SequenceSource sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    auto snapshot = scorer.compute(p, 2200, advance_to(sequences, 8));
    CRUCIBLE_TEST_ASSERT(kTest, score_of(snapshot) < 900);
    CRUCIBLE_TEST_ASSERT(
        kTest, snapshot.peek().drop_rate_ppm.match(
                   [](std::uint32_t rate) { return rate >= test_policy().drop_critical_ppm; }, [] { return false; }));
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.peek().issues.test(topology::HealthIssue::ThermalWarn));
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.peek().issues.test(topology::HealthIssue::ClockDegraded));
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.peek().issues.test(topology::HealthIssue::CorrectedEccTrend));
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.peek().issues.test(topology::HealthIssue::DropRateCritical));
    ::fixy::check::pass(kTest, "  test_thermal_ecc_and_drops_degrade_score: PASSED\n");
}

static void test_an_older_sample_is_rejected() {
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 2, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    auto const p = peer(33);

    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(10, 0, 1)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(11, 0, 9)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         !scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(12, 0, 8)));
    // The position of one source does not refuse an older sample of another source.
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_drops(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, drops(100000, 10, 3)));
    CRUCIBLE_TEST_ASSERT(
        kTest, !scorer.update_drops(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, drops(110000, 10, 2)));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_drops(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, drops(110000, 10, 4)));
    CRUCIBLE_TEST_ASSERT(kTest, !scorer.update_wear(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p,
                                                    topology::WearSample{.used_ppm = 1000001, .sequence = 5}));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_wear(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p,
                                                   topology::WearSample{.used_ppm = 900000, .sequence = 5}));
    ::fixy::check::pass(kTest, "  test_an_older_sample_is_rejected: PASSED\n");
}

static void test_permanent_fault_is_sticky() {
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 2, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    auto const p = peer(4);
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.record_heartbeat(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, 1000, 1));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.record_heartbeat(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, 2000, 2));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(0, 0, 3)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(0, 1, 4)));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_thermal(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p,
                                     topology::ThermalSample{.temperature_millicelsius = 40000, .sequence = 5}));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_drops(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, drops(100000, 0, 6)));

    ::fixy::SequenceSource sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    auto failed = scorer.compute(p, 2500, advance_to(sequences, 7));
    CRUCIBLE_TEST_ASSERT(kTest, failed.peek().state == topology::HealthState::Permanent);
    CRUCIBLE_TEST_ASSERT(kTest, failed.peek().issues.test(topology::HealthIssue::UncorrectedEcc));

    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(0, 1, 8)));
    auto still_failed = scorer.compute(p, 2600, advance_to(sequences, 9));
    CRUCIBLE_TEST_ASSERT(kTest, still_failed.peek().state == topology::HealthState::Permanent);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.transition_event_count() == 1);
    ::fixy::check::pass(kTest, "  test_permanent_fault_is_sticky:    PASSED\n");
}

// The score of a peer whose only weighted risk is the trend of its corrected
// ECC count, after a rise of `delta` in that count.  The score is 1000 minus
// the risk.
static std::uint16_t score_after_corrected_delta(std::uint64_t delta) {
    topology::HealthPolicy policy = test_policy();
    policy.weights = topology::HealthWeights{.phi = 0, .thermal = 0, .ecc = 1, .drop = 0, .wear = 0};
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 2, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, policy);
    auto const p = peer(5);
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(0, 0, 1)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.update_ecc(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p, ecc(delta, 0, 2)));
    ::fixy::SequenceSource sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    auto snapshot = scorer.compute(p, 2000, advance_to(sequences, 3));
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.peek().issues.test(topology::HealthIssue::CorrectedEccTrend));
    return score_of(snapshot);
}

// The risk of a corrected ECC trend is 400 plus ten for each corrected error,
// clamped at 1000.  Each delta below gives the full risk.  A sum that wraps
// in 32 bits or a product that wraps in 64 bits would give a small risk and a
// high score.
static void test_large_corrected_delta_gives_full_risk() {
    // 400 + 10 * d passes 2^32 at d = 429,496,690, and its low 32 bits are 4.
    CRUCIBLE_TEST_ASSERT(kTest, score_after_corrected_delta(429496689) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, score_after_corrected_delta(429496690) == 0);
    // 10 * 2^63 wraps to 0 in 64 bits, so the wrapped risk is 400.
    CRUCIBLE_TEST_ASSERT(kTest, score_after_corrected_delta(std::uint64_t{1} << 63) == 0);
    // 10 * (2^64 - 1) wraps to 2^64 - 10, and 400 more wraps to 390.
    CRUCIBLE_TEST_ASSERT(kTest, score_after_corrected_delta(~std::uint64_t{0}) == 0);
    // A delta at the threshold of the policy gives 400 + 40.
    CRUCIBLE_TEST_ASSERT(kTest, score_after_corrected_delta(4) == 1000 - 440);
    ::fixy::check::pass(kTest, "  test_large_corrected_delta_gives_full_risk: PASSED\n");
}

// Only the source grades a snapshot.  A peer with no sample, and a sample of a
// position that the source has not reached, give the infinite grade, which
// claims nothing about the age of the snapshot.
static void test_grade_comes_from_the_source() {
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 2, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    ::fixy::SequenceSource sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    advance_to(sequences, 3);

    auto const unknown = scorer.current(peer(40), sequences);
    CRUCIBLE_TEST_ASSERT(kTest, unknown.peek().issues.test(topology::HealthIssue::MissingSample));
    CRUCIBLE_TEST_ASSERT(kTest, unknown.is_infinite() && unknown.peek().state == topology::HealthState::Unknown);
    CRUCIBLE_TEST_ASSERT(kTest, unknown.peek().sequence == 3);

    auto const p = peer(41);
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_thermal(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p,
                                     topology::ThermalSample{.temperature_millicelsius = 40000, .sequence = 5}));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.current(p, sequences).is_infinite());
    CRUCIBLE_TEST_ASSERT(kTest, scorer.current(p, advance_to(sequences, 6)).staleness().value == 1);
    ::fixy::check::pass(kTest, "  test_grade_comes_from_the_source:  PASSED\n");
}

// A compute makes no sample younger.  The grade is the age of the oldest sample in use,
// before the compute, after it, and at a later position.
static void test_a_compute_keeps_the_grade() {
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 2, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    auto const p = peer(50);
    feed_good_samples(scorer, p, 2);
    ::fixy::SequenceSource sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    advance_to(sequences, 50000);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.compute(p, 2100, sequences).staleness().value == 49998);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.current(p, sequences).staleness().value == 49998);

    // One younger sample of one source does not make the others younger.
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_thermal(eff::BgDrainCtx{::foundation::effects::testing::bg()}, p,
                                     topology::ThermalSample{.temperature_millicelsius = 40000, .sequence = 50000}));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.compute(p, 2100, sequences).staleness().value == 49997);
    ::fixy::check::pass(kTest, "  test_a_compute_keeps_the_grade:    PASSED\n");
}

// A device with a heartbeat alone has a grade too: the age of the compute that read its
// suspicion value.
static void test_a_heartbeat_alone_has_a_grade() {
    eff::BgDrainCtx const bg{::foundation::effects::testing::bg()};
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 1, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    ::fixy::SequenceSource sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    auto const p = peer(56);
    topology::HealthSources sources{};
    sources.set(topology::HealthSource::Heartbeat);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.declare_sources(bg, p, sources));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.record_heartbeat(bg, p, 1000));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.current(p, sequences).is_infinite());
    auto const snapshot = scorer.compute(p, 1001, advance_to(sequences, 7));
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.peek().state == topology::HealthState::Healthy && snapshot.is_fresh());
    CRUCIBLE_TEST_ASSERT(kTest, scorer.current(p, advance_to(sequences, 9)).staleness().value == 2);
    ::fixy::check::pass(kTest, "  test_a_heartbeat_alone_has_a_grade: PASSED\n");
}

// A clock that went back far before the last heartbeat proves no life.  A read that took
// its time a little before the heartbeat still sees it.
static void test_a_time_before_the_heartbeat() {
    eff::BgDrainCtx const bg{::foundation::effects::testing::bg()};
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 1, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    ::fixy::SequenceSource const sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    std::uint64_t const period = test_policy().expected_heartbeat_ns.value();
    std::uint64_t const beat = 10 * period;
    auto const p = peer(60);
    topology::HealthSources sources{};
    sources.set(topology::HealthSource::Heartbeat);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.declare_sources(bg, p, sources));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.record_heartbeat(bg, p, beat));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.compute(p, beat - period, sequences).peek().state == topology::HealthState::Healthy);
    auto const far = scorer.compute(p, beat - period - 1, sequences);
    CRUCIBLE_TEST_ASSERT(kTest, far.peek().state == topology::HealthState::Unknown && far.peek().phi.is_none());
    CRUCIBLE_TEST_ASSERT(kTest, scorer.compute(p, 0, sequences).peek().state == topology::HealthState::Unknown);
    ::fixy::check::pass(kTest, "  test_a_time_before_the_heartbeat:  PASSED\n");
}

// A link that passes no packet and drops 5,000 is no healthy link, whatever else is
// missing.  A link that got nothing gives no evidence.
static void test_a_dead_link_is_not_healthy() {
    eff::BgDrainCtx const bg{::foundation::effects::testing::bg()};
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 2, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    ::fixy::SequenceSource sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    advance_to(sequences, 10);

    auto const dead = peer(51);
    feed_good_samples(scorer, dead, 1);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.compute(dead, 2100, sequences).peek().state == topology::HealthState::Healthy);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_drops(bg, dead, drops(200000, 5000, 9)));
    auto const lost = scorer.compute(dead, 2100, sequences);
    CRUCIBLE_TEST_ASSERT(kTest, lost.peek().drop_rate_ppm == ::fixy::some(std::uint32_t{1000000}));
    CRUCIBLE_TEST_ASSERT(kTest, lost.peek().issues.test(topology::HealthIssue::DropRateCritical));
    CRUCIBLE_TEST_ASSERT(kTest, score_of(lost) < 1000);

    auto const idle = peer(52);
    feed_good_samples(scorer, idle, 1);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.compute(idle, 2100, sequences).peek().state == topology::HealthState::Healthy);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_drops(bg, idle, drops(200000, 0, 9)));
    auto const quiet = scorer.compute(idle, 2100, sequences);
    CRUCIBLE_TEST_ASSERT(kTest, quiet.peek().state == topology::HealthState::Unknown);
    CRUCIBLE_TEST_ASSERT(kTest, quiet.peek().score.is_none() && quiet.peek().drop_rate_ppm.is_none());
    CRUCIBLE_TEST_ASSERT(kTest, quiet.peek().missing.test(topology::HealthSource::Drops)
                                    && !quiet.peek().missing.test(topology::HealthSource::Ecc));
    ::fixy::check::pass(kTest, "  test_a_dead_link_is_not_healthy:   PASSED\n");
}

// A peer that nobody measured is Unknown, with no score, no suspicion value and the
// infinite grade, also after a compute.
static void test_no_sample_is_unknown() {
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 1, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    ::fixy::SequenceSource sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    // The second peer finds no slot in a scorer of one peer.
    for (std::uint64_t const name : ::fixy::FixedArray<std::uint64_t, 2>{53, 54}) {
        auto const nothing = scorer.compute(peer(name), 9000000, advance_to(sequences, name));
        CRUCIBLE_TEST_ASSERT(kTest, nothing.peek().state == topology::HealthState::Unknown && nothing.is_infinite());
        CRUCIBLE_TEST_ASSERT(kTest, nothing.peek().score.is_none() && nothing.peek().phi.is_none());
        CRUCIBLE_TEST_ASSERT(kTest, nothing.peek().issues.test(topology::HealthIssue::MissingSample));
        CRUCIBLE_TEST_ASSERT(kTest, nothing.peek().missing == topology::each_health_source());
    }
    CRUCIBLE_TEST_ASSERT(kTest, scorer.transition_event_count() == 0);
    ::fixy::check::pass(kTest, "  test_no_sample_is_unknown:         PASSED\n");
}

// Samples can come faster than computes.  An error between two of them stays, also when a
// later sample shows none and when the device starts again.  One counter sample that
// comes two times is one sample.
static void test_no_error_gets_lost_between_computes() {
    eff::BgDrainCtx const bg{::foundation::effects::testing::bg()};
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 4, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    ::fixy::SequenceSource sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    advance_to(sequences, 30);

    auto const failed = peer(57);
    feed_good_samples(scorer, failed, 1);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_ecc(bg, failed, ecc(0, 1, 10)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_ecc(bg, failed, ecc(0, 1, 11)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         scorer.compute(failed, 2100, sequences).peek().state == topology::HealthState::Permanent);

    auto const restarted = peer(58);
    feed_good_samples(scorer, restarted, 1);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_ecc(bg, restarted, ecc(0, 1, 10)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_ecc(bg, restarted, ecc(0, 0, 11)));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.compute(restarted, 2100, sequences).peek().issues.test(topology::HealthIssue::UncorrectedEcc));

    // The change stays until the next sample, and the next sample starts a new one.
    auto const trend = peer(59);
    feed_good_samples(scorer, trend, 1);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_ecc(bg, trend, ecc(500, 0, 10)));
    for (unsigned compute = 0; compute < 2; ++compute) {
        CRUCIBLE_TEST_ASSERT(
            kTest, scorer.compute(trend, 2100, sequences).peek().issues.test(topology::HealthIssue::CorrectedEccTrend));
    }
    CRUCIBLE_TEST_ASSERT(kTest, !scorer.update_ecc(bg, trend, ecc(500, 0, 10)));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.compute(trend, 2100, sequences).peek().issues.test(topology::HealthIssue::CorrectedEccTrend));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_ecc(bg, trend, ecc(500, 0, 11)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.compute(trend, 2100, sequences).peek().issues.none());

    // A compute that ends as Unknown, here for a missing temperature, clears no error.  The
    // first compute with a state still takes it into account.
    auto const late = peer(61);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.record_heartbeat(bg, late, 2000, 1));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_ecc(bg, late, ecc(0, 0, 1)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_ecc(bg, late, ecc(500, 0, 2)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_drops(bg, late, drops(100000, 0, 1)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_drops(bg, late, drops(200000, 0, 2)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_wear(bg, late, topology::WearSample{.used_ppm = 1000, .sequence = 2}));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.compute(late, 2100, sequences).peek().state == topology::HealthState::Unknown);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_ecc(bg, late, ecc(500, 0, 3)));
    CRUCIBLE_TEST_ASSERT(
        kTest,
        scorer.update_thermal(bg, late, topology::ThermalSample{.temperature_millicelsius = 40000, .sequence = 3}));
    auto const first_state = scorer.compute(late, 2100, sequences);
    CRUCIBLE_TEST_ASSERT(kTest, first_state.peek().state != topology::HealthState::Unknown);
    CRUCIBLE_TEST_ASSERT(kTest, first_state.peek().issues.test(topology::HealthIssue::CorrectedEccTrend));
    ::fixy::check::pass(kTest, "  test_no_error_gets_lost_between_computes: PASSED\n");
}

// A counter that goes back comes from a device that started again.  The sample is a new
// baseline, so the state is Unknown until the next one, and no old total counts as new
// errors.  A peer that was Suspect before it recovers after it.
static void test_a_counter_that_goes_back_starts_again() {
    eff::BgDrainCtx const bg{::foundation::effects::testing::bg()};
    auto scorer = topology::mint_topology_health<eff::ColdInitCtx, 2, 4>(
        eff::ColdInitCtx{::foundation::effects::testing::init()}, test_policy());
    ::fixy::SequenceSource sequences =
        ::fixy::mint_sequence_source(eff::ColdInitCtx{::foundation::effects::testing::init()});
    advance_to(sequences, 20);
    auto const p = peer(55);
    feed_good_samples(scorer, p, 1);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.compute(p, 2100, sequences).peek().state == topology::HealthState::Healthy);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.compute(p, 7000, sequences).peek().state == topology::HealthState::Suspect);

    CRUCIBLE_TEST_ASSERT(kTest, scorer.record_heartbeat(bg, p, 7000, 5));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_drops(bg, p, drops(50, 7, 6)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.compute(p, 7001, sequences).peek().state == topology::HealthState::Unknown);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.update_drops(bg, p, drops(1050, 7, 7)));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.compute(p, 7001, sequences).peek().state == topology::HealthState::Recovered);
    ::fixy::check::pass(kTest, "  test_a_counter_that_goes_back_starts_again: PASSED\n");
}

int main() {
    static_assert(topology::CtxFitsHealthMint<eff::ColdInitCtx>);
    static_assert(!topology::CtxFitsHealthMint<eff::BgDrainCtx>);
    static_assert(topology::CtxFitsHealthUpdate<eff::BgDrainCtx>);
    static_assert(!topology::CtxFitsHealthUpdate<eff::HotFgCtx>);
    static_assert(::foundation::diag::is_diagnostic_class_v<topology::Health_Degraded>);

    ::fixy::report(::fixy::Sink::Out, "test_topology_health: 15 groups\n");
    test_name_accessors();
    test_healthy_snapshot_is_stale_wrapped();
    test_phi_delay_drives_suspect_state();
    test_thermal_ecc_and_drops_degrade_score();
    test_an_older_sample_is_rejected();
    test_permanent_fault_is_sticky();
    test_large_corrected_delta_gives_full_risk();
    test_grade_comes_from_the_source();
    test_a_compute_keeps_the_grade();
    test_a_heartbeat_alone_has_a_grade();
    test_a_time_before_the_heartbeat();
    test_a_dead_link_is_not_healthy();
    test_no_sample_is_unknown();
    test_no_error_gets_lost_between_computes();
    test_a_counter_that_goes_back_starts_again();
    ::fixy::check::pass(kTest, "test_topology_health: all passed\n");
    return 0;
}
