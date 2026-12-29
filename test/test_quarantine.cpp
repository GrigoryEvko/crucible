#include <crucible/warden/Quarantine.h>

#include <fixy/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/reflect/EnumName.h>

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdio>
#include <type_traits>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace cog = crucible::cog;
namespace fe = ::foundation::effects;
namespace observe = crucible::observe;
namespace perm = ::foundation::permissions;
namespace warden = crucible::warden;
namespace topology = crucible::topology;

static ::fixy::ColdInitCtx init_ctx() { return ::fixy::ColdInitCtx{fe::testing::init()}; }

static ::fixy::BgDrainCtx bg_ctx() { return ::fixy::BgDrainCtx{fe::testing::bg()}; }

static cog::CogIdentity peer(std::uint64_t lo) {
    cog::CogIdentity id{};
    id.uuid = cog::Uuid{0x118, lo};
    id.level = cog::CogLevel::L0_Atomic;
    id.kind = cog::CogKind::NicPort;
    return id;
}

static warden::QuarantineConfig test_config() {
    warden::QuarantineConfig config{};
    config.suspect_at_or_below = topology::HealthScore{900};
    config.quarantine_at_or_below = topology::HealthScore{500};
    config.recovery_probe_count = ::fixy::mint_refined<::fixy::positive>(std::uint16_t{3});
    config.permanent_after_ns = ::fixy::mint_refined<::fixy::positive>(std::uint64_t{1000});
    config.canary_load_ppm = 20000;
    return config;
}

// The snapshot of a scorer, at the grade that its producer gives it after age more
// positions.
static ::fixy::Stale<topology::HealthSnapshot> graded(topology::HealthSnapshot const& snapshot, std::uint64_t age = 0) {
    ::fixy::SequenceSource sequences = ::fixy::mint_sequence_source(init_ctx());
    ::fixy::SequenceStamp const sampled = sequences.stamp();
    for (std::uint64_t step = 0; step < age; ++step)
        static_cast<void>(sequences.advance());
    return ::fixy::Stale<topology::HealthSnapshot>::at(snapshot, sequences, sampled);
}

static ::fixy::Stale<topology::HealthSnapshot> health(std::uint16_t score, topology::HealthState state,
                                                      std::uint64_t sequence, std::uint64_t age = 0) {
    topology::HealthSnapshot out{};
    out.score = ::fixy::some(topology::HealthScore{score});
    out.state = state;
    out.sequence = sequence;
    return graded(out, age);
}

static observe::ProbeOutcome probe(bool ok, std::uint64_t sequence) {
    observe::ProbeOutcome out{};
    out.failure = ok ? observe::SyntheticProbeFailureClass::None : observe::SyntheticProbeFailureClass::Timeout;
    out.sequence = sequence;
    return out;
}

static void test_names() {
    static_assert(::fixy::enum_name_text(warden::QuarantineState::Quarantined) == "Quarantined");
    static_assert(::fixy::enum_name_text(warden::QuarantineSignal::OperatorOverride) == "OperatorOverride");
    static_assert(::fixy::enum_name_text(static_cast<warden::QuarantineState>(0xFF)) == "<unknown QuarantineState>");
    ::fixy::check::pass(kTest, "  test_names:                              PASSED\n");
}

// A time close to the events of a test, so no Cog is silent then.
constexpr std::uint64_t kSoon = 1000;

static void test_health_hysteresis() {
    auto policy = warden::mint_quarantine_policy<4>(init_ctx(), test_config());
    auto target = peer(1);

    CRUCIBLE_TEST_ASSERT(kTest,
                         policy.on_health_event(bg_ctx(), target, health(850, topology::HealthState::Suspect, 1), 100));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, kSoon) == warden::QuarantineState::Suspect);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, kSoon).admitted_load_ppm == 300000);

    CRUCIBLE_TEST_ASSERT(
        kTest, policy.on_health_event(bg_ctx(), target, health(400, topology::HealthState::Quarantined, 2), 200));
    auto snapshot = policy.current(target, kSoon);
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.state == warden::QuarantineState::Quarantined);
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.admitted_load_ppm == 0);
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.quarantine_since_ns == 200);
    CRUCIBLE_TEST_ASSERT(kTest, policy.transition_event_count() == 2);

    CRUCIBLE_TEST_ASSERT(
        kTest, policy.on_health_event(bg_ctx(), target, health(1000, topology::HealthState::Healthy, 3), 300));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, kSoon) == warden::QuarantineState::Quarantined);

    // A fact whose sequence goes backward is refused and changes nothing.
    CRUCIBLE_TEST_ASSERT(
        kTest, !policy.on_health_event(bg_ctx(), target, health(100, topology::HealthState::Quarantined, 1), 400));
    CRUCIBLE_TEST_ASSERT(kTest, policy.transition_event_count() == 2);

    ::fixy::check::pass(kTest, "  test_health_hysteresis:                  PASSED\n");
}

// No news is not good news.  A Cog that no fact named is Unknown and gets no work.  A
// snapshot with no evidence changes no state, and neither does a good one that is older
// than the configuration admits or has the infinite grade.  Each signals that no data
// came.
static void test_no_health_data_changes_no_state() {
    warden::QuarantineConfig config = test_config();
    config.most_health_staleness = 5;
    auto policy = warden::mint_quarantine_policy<4>(init_ctx(), config);
    auto target = peer(60);
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, kSoon) == warden::QuarantineState::Unknown);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, kSoon).admitted_load_ppm == 0);

    topology::HealthSnapshot unknown{};
    unknown.sequence = 1;
    CRUCIBLE_TEST_ASSERT(kTest, policy.on_health_event(bg_ctx(), target, graded(unknown), 100));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, kSoon) == warden::QuarantineState::Unknown);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, kSoon).signals.test(warden::QuarantineSignal::NoHealthData));
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, kSoon).admitted_load_ppm == 0);

    CRUCIBLE_TEST_ASSERT(
        kTest, policy.on_health_event(bg_ctx(), target, health(1000, topology::HealthState::Healthy, 2, 5), 200));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, kSoon) == warden::QuarantineState::Healthy);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, kSoon).admitted_load_ppm == 1000000);

    // The state of a known Cog stays, and the old score does not.
    CRUCIBLE_TEST_ASSERT(
        kTest, policy.on_health_event(bg_ctx(), target, health(1000, topology::HealthState::Healthy, 3, 6), 300));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, kSoon) == warden::QuarantineState::Healthy);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, kSoon).signals.test(warden::QuarantineSignal::NoHealthData));
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, kSoon).health_score.is_none());

    // An old good snapshot gives no work to a Cog that nobody knew.
    auto stranger = peer(64);
    CRUCIBLE_TEST_ASSERT(kTest, policy.on_health_event(bg_ctx(), stranger,
                                                       ::fixy::Stale<topology::HealthSnapshot>::at_infinity(
                                                           health(1000, topology::HealthState::Healthy, 1).peek()),
                                                       400));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(stranger, kSoon) == warden::QuarantineState::Unknown);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(stranger, kSoon).admitted_load_ppm == 0);
    CRUCIBLE_TEST_ASSERT(kTest, policy.transition_event_count() == 1);

    // A suspicion about a Cog that nobody proved shows its signal, and it gives no load.
    auto broken = peer(61);
    CRUCIBLE_TEST_ASSERT(kTest,
                         policy.on_asymmetric_failure(bg_ctx(), broken, topology::FailureClass::TxBroken, 100, 1));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(broken, kSoon) == warden::QuarantineState::Unknown);
    CRUCIBLE_TEST_ASSERT(kTest,
                         policy.current(broken, kSoon).signals.test(warden::QuarantineSignal::AsymmetricSuspect));
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(broken, kSoon).admitted_load_ppm == 0);
    ::fixy::check::pass(kTest, "  test_no_health_data_changes_no_state:    PASSED\n");
}

// A Cog that died gives no more samples, so its last bad snapshot counts at each age.
static void test_old_bad_news_still_counts() {
    auto policy = warden::mint_quarantine_policy<4>(init_ctx(), test_config());
    auto target = peer(62);
    CRUCIBLE_TEST_ASSERT(
        kTest, policy.on_health_event(bg_ctx(), target, health(1000, topology::HealthState::Healthy, 1), 100));
    CRUCIBLE_TEST_ASSERT(
        kTest, policy.on_health_event(bg_ctx(), target, health(700, topology::HealthState::Suspect, 2, 9), 200));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, kSoon) == warden::QuarantineState::Suspect);
    CRUCIBLE_TEST_ASSERT(kTest, policy.on_health_event(bg_ctx(), target,
                                                       ::fixy::Stale<topology::HealthSnapshot>::at_infinity(
                                                           health(100, topology::HealthState::Quarantined, 3).peek()),
                                                       300));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, kSoon) == warden::QuarantineState::Quarantined);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, kSoon).admitted_load_ppm == 0);
    CRUCIBLE_TEST_ASSERT(kTest, !policy.current(target, kSoon).signals.test(warden::QuarantineSignal::NoHealthData));
    ::fixy::check::pass(kTest, "  test_old_bad_news_still_counts:          PASSED\n");
}

// The scorer and the policy together.  A peer is healthy, and then each of its sources
// stops.  Its samples grow old, its suspicion value grows, and the policy takes its work.
static void test_a_dead_peer_gets_no_work() {
    auto scorer = topology::mint_topology_health<::fixy::ColdInitCtx, 1, 4>(init_ctx());
    auto policy = warden::mint_quarantine_policy<1>(init_ctx(), test_config());
    ::fixy::SequenceSource sequences = ::fixy::mint_sequence_source(init_ctx());
    auto target = peer(63);
    topology::HealthSources sources{};
    sources.set(topology::HealthSource::Heartbeat);
    sources.set(topology::HealthSource::Thermal);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.declare_sources(bg_ctx(), target, sources));
    CRUCIBLE_TEST_ASSERT(kTest, scorer.record_heartbeat(bg_ctx(), target, 1000));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_thermal(bg_ctx(), target, topology::ThermalSample{.temperature_millicelsius = 40000}));
    CRUCIBLE_TEST_ASSERT(kTest,
                         policy.on_health_event(bg_ctx(), target, scorer.compute(target, 1001, sequences), 1001));
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, kSoon).admitted_load_ppm == 1000000);

    for (unsigned step = 0; step < 100; ++step)
        static_cast<void>(sequences.advance());
    std::uint64_t const much_later = 1000000000000;
    auto const last_word = scorer.compute(target, much_later, sequences);
    CRUCIBLE_TEST_ASSERT(kTest, last_word.staleness().value == 100);
    CRUCIBLE_TEST_ASSERT(kTest, policy.on_health_event(bg_ctx(), target, last_word, much_later));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, kSoon) == warden::QuarantineState::Quarantined);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, kSoon).admitted_load_ppm == 0);
    ::fixy::check::pass(kTest, "  test_a_dead_peer_gets_no_work:           PASSED\n");
}

// A Cog that was healthy and then falls silent loses its work, from its last good sample
// to a load of 0.  No event names the silence, so the read sees it by its time.
static void test_a_silent_cog_loses_its_work() {
    constexpr std::uint64_t kGood = 1000;
    std::uint64_t const last_moment = kGood + test_config().most_silence_ns.value();

    // No event at all after the last good one.
    auto policy = warden::mint_quarantine_policy<2>(init_ctx(), test_config());
    auto target = peer(65);
    CRUCIBLE_TEST_ASSERT(
        kTest, policy.on_health_event(bg_ctx(), target, health(1000, topology::HealthState::Healthy, 1), kGood));
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, last_moment).admitted_load_ppm == 1000000);
    auto const silent = policy.current(target, last_moment + 1);
    CRUCIBLE_TEST_ASSERT(kTest, silent.state == warden::QuarantineState::Unknown && silent.admitted_load_ppm == 0);
    CRUCIBLE_TEST_ASSERT(kTest, silent.signals.test(warden::QuarantineSignal::NoHealthData));
    CRUCIBLE_TEST_ASSERT(kTest, silent.health_score.is_none());

    // The sweep gives a caller that acts on events the event of the silence, one time.
    CRUCIBLE_TEST_ASSERT(kTest, policy.retire_silent_cogs(bg_ctx(), last_moment) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, policy.retire_silent_cogs(bg_ctx(), last_moment + 1) == 1);
    CRUCIBLE_TEST_ASSERT(kTest, policy.retire_silent_cogs(bg_ctx(), last_moment + 2) == 0);
    auto const event = policy.transition_event_at(1).expect("the sweep recorded the silence");
    CRUCIBLE_TEST_ASSERT(kTest, event.from == warden::QuarantineState::Healthy
                                    && event.to == warden::QuarantineState::Unknown && event.admitted_load_ppm == 0);

    // Good news brings the work back.
    CRUCIBLE_TEST_ASSERT(
        kTest,
        policy.on_health_event(bg_ctx(), target, health(1000, topology::HealthState::Healthy, 2), last_moment + 3));
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, last_moment + 3).admitted_load_ppm == 1000000);

    // A suspect Cog admits a part of the load, so it loses it too.  An isolated one stays.
    CRUCIBLE_TEST_ASSERT(kTest, policy.on_health_event(bg_ctx(), target, health(700, topology::HealthState::Suspect, 3),
                                                       last_moment + 4));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, last_moment + 4) == warden::QuarantineState::Suspect);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, 3 * last_moment).admitted_load_ppm == 0);
    auto isolated = peer(66);
    CRUCIBLE_TEST_ASSERT(
        kTest, policy.on_health_event(bg_ctx(), isolated, health(100, topology::HealthState::Quarantined, 1), kGood));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(isolated, 3 * last_moment) == warden::QuarantineState::Quarantined);

    // The scorer and the policy for a device with a temperature alone.  Its samples stop,
    // and the scorer goes on.  The old good snapshots prove nothing, so the load ends.
    auto scorer = topology::mint_topology_health<::fixy::ColdInitCtx, 1, 4>(init_ctx());
    auto judge = warden::mint_quarantine_policy<1>(init_ctx(), test_config());
    ::fixy::SequenceSource sequences = ::fixy::mint_sequence_source(init_ctx());
    auto device = peer(67);
    topology::HealthSources sources{};
    sources.set(topology::HealthSource::Thermal);
    CRUCIBLE_TEST_ASSERT(kTest, scorer.declare_sources(bg_ctx(), device, sources));
    CRUCIBLE_TEST_ASSERT(
        kTest, scorer.update_thermal(bg_ctx(), device, topology::ThermalSample{.temperature_millicelsius = 40000}));
    std::uint64_t const period = test_config().most_silence_ns.value() / 4;
    for (std::uint64_t round = 0; round <= 5; ++round) {
        std::uint64_t const now = kGood + round * period;
        CRUCIBLE_TEST_ASSERT(kTest,
                             judge.on_health_event(bg_ctx(), device, scorer.compute(device, now, sequences), now));
        auto const seen = judge.current(device, now);
        CRUCIBLE_TEST_ASSERT(kTest, seen.admitted_load_ppm == (round <= 4 ? 1000000u : 0u));
        CRUCIBLE_TEST_ASSERT(kTest, seen.signals.test(warden::QuarantineSignal::NoHealthData) == (round != 0));
        static_cast<void>(sequences.advance());
    }
    CRUCIBLE_TEST_ASSERT(kTest, judge.state(device, kGood + 5 * period) == warden::QuarantineState::Unknown);
    ::fixy::check::pass(kTest, "  test_a_silent_cog_loses_its_work:        PASSED\n");
}

// A clock that goes back never keeps a load for longer than two bounds, and never reads
// as a silence of a wrapped difference.
static void test_a_clock_that_goes_back() {
    std::uint64_t const bound = test_config().most_silence_ns.value();
    std::uint64_t const good = 100 * bound;
    auto policy = warden::mint_quarantine_policy<1>(init_ctx(), test_config());
    auto target = peer(68);
    CRUCIBLE_TEST_ASSERT(
        kTest, policy.on_health_event(bg_ctx(), target, health(1000, topology::HealthState::Healthy, 1), good));

    // A read that took its time a little before the fact sees the state.
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, good - 1) == warden::QuarantineState::Healthy);
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, good - bound) == warden::QuarantineState::Healthy);

    // A larger step back, down to the start of the clock, proves nothing.
    for (std::uint64_t const now : ::fixy::FixedArray<std::uint64_t, 3>{good - bound - 1, 1, 0}) {
        CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, now) == warden::QuarantineState::Unknown);
        CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, now).admitted_load_ppm == 0);
    }
    CRUCIBLE_TEST_ASSERT(kTest,
                         policy.state(target, ::fixy::max_of<std::uint64_t>) == warden::QuarantineState::Unknown);

    // The next good fact on the new clock starts the bound anew there, and not at the old
    // time.  Its first event is the one of the silence.
    CRUCIBLE_TEST_ASSERT(kTest,
                         policy.on_health_event(bg_ctx(), target, health(1000, topology::HealthState::Healthy, 2), 10));
    CRUCIBLE_TEST_ASSERT(kTest, policy.transition_event_count() == 3);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, 10 + bound).admitted_load_ppm == 1000000);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, 11 + bound).admitted_load_ppm == 0);
    ::fixy::check::pass(kTest, "  test_a_clock_that_goes_back:             PASSED\n");
}

// One Cog with its scorer and its policy, in rounds of one second.  Its link passes
// packets only when work is there and the policy admits a load.  Each other source gives a
// good sample in each round.
class IdleCog {
    using Scorer = topology::CompositeHealthScorer<1, 4, 4>;

    cog::CogIdentity cog_;
    Scorer scorer_ = topology::mint_topology_health<::fixy::ColdInitCtx, 1, 4>(init_ctx());
    warden::QuarantinePolicy<1> policy_ = warden::mint_quarantine_policy<1>(init_ctx(), test_config());
    ::fixy::SequenceSource sequences_ = ::fixy::mint_sequence_source(init_ctx());
    topology::DropCounters link_{};
    std::uint64_t round_ = 0;

public:
    static constexpr std::uint64_t kRoundNs = 1000000000;

    explicit IdleCog(cog::CogIdentity const& cog) noexcept : cog_{cog} {}

    // Runs one round, and gives the load that the policy admits after it.
    [[nodiscard]] std::uint32_t run(bool has_work, bool is_probed) {
        std::uint64_t const now = ++round_ * kRoundNs;
        std::uint64_t const position = round_;
        static_cast<void>(sequences_.advance());
        bool const passes_packets = has_work && policy_.current(cog_, now).admitted_load_ppm != 0;
        if (passes_packets) link_.rx_packets.advance(link_.rx_packets.get() + 1000);
        link_.sequence = position;
        topology::EccCounters errors{};
        errors.sequence = position;
        CRUCIBLE_TEST_ASSERT(kTest, scorer_.record_heartbeat(bg_ctx(), cog_, now, position));
        CRUCIBLE_TEST_ASSERT(kTest, scorer_.update_thermal(bg_ctx(), cog_,
                                                           topology::ThermalSample{.temperature_millicelsius = 40000,
                                                                                   .sequence = position}));
        CRUCIBLE_TEST_ASSERT(kTest, scorer_.update_ecc(bg_ctx(), cog_, errors));
        CRUCIBLE_TEST_ASSERT(kTest, scorer_.update_drops(bg_ctx(), cog_, link_));
        CRUCIBLE_TEST_ASSERT(
            kTest, scorer_.update_wear(bg_ctx(), cog_, topology::WearSample{.used_ppm = 1000, .sequence = position}));
        CRUCIBLE_TEST_ASSERT(kTest,
                             policy_.on_health_event(bg_ctx(), cog_, scorer_.compute(cog_, now, sequences_), now));
        if (is_probed) {
            CRUCIBLE_TEST_ASSERT(kTest, policy_.record_recovery_probe(bg_ctx(), cog_, probe(true, position), now));
        }
        return policy_.current(cog_, now).admitted_load_ppm;
    }
};

// A Cog with no work comes back.  With no load no packet passes, so only its probes can
// prove it.  They give it the canary load, and the packets of that load prove the rest.
static void test_an_idle_cog_gets_work_again() {
    constexpr std::uint32_t kFull = 1000000;
    constexpr std::uint32_t kCanary = 20000;
    constexpr unsigned kHour = 3600;

    // A new Cog, with no probe: nothing ever proves it.
    IdleCog alone{peer(70)};
    for (unsigned round = 0; round < kHour; ++round)
        CRUCIBLE_TEST_ASSERT(kTest, alone.run(true, false) == 0);

    // A new Cog, from its start to its full load.  Three probes prove the canary load.  The
    // round after them passes packets, and that proves the Cog.
    IdleCog target{peer(71)};
    CRUCIBLE_TEST_ASSERT(kTest, target.run(true, true) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, target.run(true, true) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, target.run(true, true) == kCanary);
    CRUCIBLE_TEST_ASSERT(kTest, target.run(true, true) == kFull);

    // An idle hour with probes.  The Cog keeps its load for the bound, and then the canary
    // load for the whole hour.  The first round with work brings the full load back.
    unsigned rounds_at_canary = 0;
    for (unsigned round = 0; round < kHour; ++round) {
        std::uint32_t const load = target.run(false, true);
        CRUCIBLE_TEST_ASSERT(kTest, load == (round < 60 ? kFull : kCanary));
        if (load == kCanary) ++rounds_at_canary;
    }
    CRUCIBLE_TEST_ASSERT(kTest, rounds_at_canary == kHour - 60);
    CRUCIBLE_TEST_ASSERT(kTest, target.run(true, true) == kFull);

    // An idle hour with no probe ends at no load, and three probes bring the Cog back.
    for (unsigned round = 0; round < kHour; ++round)
        CRUCIBLE_TEST_ASSERT(kTest, target.run(false, false) == (round < 60 ? kFull : 0));
    CRUCIBLE_TEST_ASSERT(kTest, target.run(true, true) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, target.run(true, true) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, target.run(true, true) == kCanary);
    CRUCIBLE_TEST_ASSERT(kTest, target.run(true, true) == kFull);
    ::fixy::check::pass(kTest, "  test_an_idle_cog_gets_work_again:        PASSED\n");
}

// An old bad snapshot makes a state worse, but it proves none.  A device that said "warm"
// one time and died gives that sample for ever, and it loses its load with the bound.
static void test_an_old_bad_snapshot_proves_no_state() {
    constexpr std::uint64_t kSecond = 1000000000;
    auto policy = warden::mint_quarantine_policy<2>(init_ctx(), test_config());
    auto target = peer(72);
    CRUCIBLE_TEST_ASSERT(kTest,
                         policy.on_health_event(bg_ctx(), target, health(1000, topology::HealthState::Healthy, 0), 0));
    for (std::uint64_t second = 1; second <= 120; ++second) {
        std::uint64_t const now = second * kSecond;
        CRUCIBLE_TEST_ASSERT(kTest, policy.on_health_event(
                                        bg_ctx(), target, health(700, topology::HealthState::Suspect, second, 9), now));
        CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, now).admitted_load_ppm <= (second <= 60 ? 300000u : 0u));
        if (second <= 60) CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, now) == warden::QuarantineState::Suspect);
    }

    // A failed probe ends a Cog that only its probes proved.
    auto canary = peer(73);
    for (std::uint64_t sequence = 1; sequence <= 3; ++sequence)
        CRUCIBLE_TEST_ASSERT(kTest, policy.record_recovery_probe(bg_ctx(), canary, probe(true, sequence), sequence));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(canary, 4) == warden::QuarantineState::Recovered);
    CRUCIBLE_TEST_ASSERT(kTest, policy.record_recovery_probe(bg_ctx(), canary, probe(false, 4), 4));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(canary, 4) == warden::QuarantineState::Unknown);
    CRUCIBLE_TEST_ASSERT(kTest, policy.record_recovery_probe(bg_ctx(), canary, probe(true, 5), 5));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(canary, 5) == warden::QuarantineState::Unknown);
    ::fixy::check::pass(kTest, "  test_an_old_bad_snapshot_proves_no_state: PASSED\n");
}

static void test_asymmetric_failure_policy() {
    auto policy = warden::mint_quarantine_policy<4>(init_ctx(), test_config());

    auto tx = peer(2);
    CRUCIBLE_TEST_ASSERT(kTest,
                         policy.on_health_event(bg_ctx(), tx, health(1000, topology::HealthState::Healthy, 1), 100));
    CRUCIBLE_TEST_ASSERT(kTest, policy.on_asymmetric_failure(bg_ctx(), tx, topology::FailureClass::TxBroken, 100, 1));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(tx, kSoon) == warden::QuarantineState::Suspect);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(tx, kSoon).signals.test(warden::QuarantineSignal::AsymmetricSuspect));

    auto dead = peer(3);
    CRUCIBLE_TEST_ASSERT(kTest,
                         policy.on_asymmetric_failure(bg_ctx(), dead, topology::FailureClass::BidiFailed, 100, 2));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(dead, kSoon) == warden::QuarantineState::Quarantined);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(dead, kSoon).signals.test(warden::QuarantineSignal::AsymmetricDead));

    ::fixy::check::pass(kTest, "  test_asymmetric_failure_policy:          PASSED\n");
}

static void test_recovery_canary() {
    auto policy = warden::mint_quarantine_policy<4>(init_ctx(), test_config());
    auto target = peer(4);

    CRUCIBLE_TEST_ASSERT(
        kTest, policy.on_health_event(bg_ctx(), target, health(100, topology::HealthState::Quarantined, 1), 100));
    CRUCIBLE_TEST_ASSERT(kTest, policy.record_recovery_probe(bg_ctx(), target, probe(true, 2), 200));
    CRUCIBLE_TEST_ASSERT(kTest, policy.record_recovery_probe(bg_ctx(), target, probe(true, 3), 300));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, kSoon) == warden::QuarantineState::Quarantined);
    CRUCIBLE_TEST_ASSERT(kTest, policy.record_recovery_probe(bg_ctx(), target, probe(true, 4), 400));

    auto snapshot = policy.current(target, kSoon);
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.state == warden::QuarantineState::Recovered);
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.consecutive_recovery_probes == 3);
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.admitted_load_ppm == 20000);
    CRUCIBLE_TEST_ASSERT(kTest, snapshot.signals.test(warden::QuarantineSignal::RecoveryThresholdMet));

    CRUCIBLE_TEST_ASSERT(
        kTest, policy.on_health_event(bg_ctx(), target, health(1000, topology::HealthState::Healthy, 5), 500));
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, kSoon) == warden::QuarantineState::Healthy);

    ::fixy::check::pass(kTest, "  test_recovery_canary:                    PASSED\n");
}

static void test_permanent_requires_operator_permission() {
    auto policy = warden::mint_quarantine_policy<4>(init_ctx(), test_config());
    auto target = peer(5);

    CRUCIBLE_TEST_ASSERT(
        kTest, policy.on_health_event(bg_ctx(), target, health(100, topology::HealthState::Quarantined, 1), 100));
    CRUCIBLE_TEST_ASSERT(kTest, policy.check_permanent_deadline(bg_ctx(), target, 1200, 2));
    auto blocked = policy.current(target, kSoon);
    CRUCIBLE_TEST_ASSERT(kTest, blocked.state == warden::QuarantineState::Quarantined);
    CRUCIBLE_TEST_ASSERT(kTest, blocked.signals.test(warden::QuarantineSignal::PermanentRequiresOperator));

    auto authority = perm::mint_permission_root<warden::quarantine_tag::OperatorOverride>(init_ctx());
    authority =
        policy.operator_override(init_ctx(), std::move(authority), target, warden::QuarantineState::Permanent, 1300, 3);
    CRUCIBLE_TEST_ASSERT(kTest, policy.state(target, kSoon) == warden::QuarantineState::Permanent);
    CRUCIBLE_TEST_ASSERT(kTest, policy.current(target, kSoon).signals.test(warden::QuarantineSignal::OperatorOverride));
    ::foundation::linear::drop(std::move(authority));

    ::fixy::check::pass(kTest, "  test_permanent_requires_operator_permission: PASSED\n");
}

static void test_event_ring_wrap_chronological_order() {
    // Indexing must be chronological, not positional.  A four-slot ring
    // is small enough that six transitions wrap it twice, leaving events
    // three through six alive with the oldest of them no longer in slot
    // zero.  The alternating states make each event distinguishable.
    auto policy = warden::mint_quarantine_policy<2, 4>(init_ctx(), test_config());
    auto target = peer(99);
    auto authority = perm::mint_permission_root<warden::quarantine_tag::OperatorOverride>(init_ctx());

    for (std::uint64_t seq = 1; seq <= 6; ++seq) {
        auto next = (seq % 2 == 1) ? warden::QuarantineState::Quarantined : warden::QuarantineState::Healthy;
        authority = policy.operator_override(init_ctx(), std::move(authority), target, next, 100u * seq, seq);
    }
    ::foundation::linear::drop(std::move(authority));

    CRUCIBLE_TEST_ASSERT(kTest, policy.transition_event_count() == 4u);

    auto const oldest = policy.transition_event_at(0).expect("the ring keeps four events");
    auto const newest = policy.transition_event_at(3).expect("the ring keeps four events");
    // Slot zero holds event five, which overwrote it, so reading the
    // storage positionally answers with the wrong event.
    CRUCIBLE_TEST_ASSERT(kTest, oldest.sequence == 3u);
    CRUCIBLE_TEST_ASSERT(kTest, newest.sequence == 6u);
    // Odd sequences quarantine and even ones return to healthy.
    CRUCIBLE_TEST_ASSERT(kTest, oldest.to == warden::QuarantineState::Quarantined);
    CRUCIBLE_TEST_ASSERT(kTest, newest.to == warden::QuarantineState::Healthy);

    std::uint64_t prev = 0;
    for (std::size_t k = 0; k < policy.transition_event_count(); ++k) {
        auto const event = policy.transition_event_at(k).expect("k is below the count of events");
        CRUCIBLE_TEST_ASSERT(kTest, event.sequence > prev);
        prev = event.sequence;
    }
    CRUCIBLE_TEST_ASSERT(kTest, prev == 6u);

    CRUCIBLE_TEST_ASSERT(kTest, policy.transition_event_at(4).is_none());

    ::fixy::check::pass(kTest, "  test_event_ring_wrap_chronological_order: PASSED\n");
}

int main() {
    static_assert(warden::CtxFitsQuarantineMint<::fixy::ColdInitCtx>);
    static_assert(!warden::CtxFitsQuarantineMint<::fixy::BgDrainCtx>);
    static_assert(warden::CtxFitsQuarantineRecord<::fixy::BgDrainCtx>);
    static_assert(!warden::CtxFitsQuarantineRecord<::fixy::HotFgCtx>);
    static_assert(warden::CtxFitsQuarantineOverride<::fixy::ColdInitCtx>);
    static_assert(!warden::CtxFitsQuarantineOverride<::fixy::BgDrainCtx>);
    static_assert(perm::PermissionRootArgs<warden::quarantine_tag::OperatorOverride, ::fixy::ColdInitCtx>);
    static_assert(!perm::PermissionRootArgs<warden::quarantine_tag::OperatorOverride, ::fixy::BgDrainCtx>);
    static_assert(!perm::PermissionRootArgs<warden::quarantine_tag::OperatorOverride, ::fixy::TestRunnerCtx>);
    static_assert(!std::is_default_constructible_v<warden::QuarantinePolicy<4>>);
    static_assert(std::is_trivially_copyable_v<warden::QuarantineSnapshot>);
    static_assert(sizeof(warden::QuarantineEvent) <= 64);

    ::fixy::report(::fixy::Sink::Out, "test_quarantine:\n");
    test_names();
    test_health_hysteresis();
    test_no_health_data_changes_no_state();
    test_old_bad_news_still_counts();
    test_a_dead_peer_gets_no_work();
    test_a_silent_cog_loses_its_work();
    test_a_clock_that_goes_back();
    test_an_idle_cog_gets_work_again();
    test_an_old_bad_snapshot_proves_no_state();
    test_asymmetric_failure_policy();
    test_recovery_canary();
    test_permanent_requires_operator_permission();
    test_event_ring_wrap_chronological_order();
    ::fixy::check::pass(kTest, "test_quarantine: all PASSED\n");
    return 0;
}
