// The compile-time checks of crucible/topology/Health.h.

#include <crucible/topology/Health.h>

namespace crucible::topology {

static_assert(sizeof(PhiMilli) == sizeof(std::uint32_t));

static_assert(sizeof(HealthScore) == sizeof(std::uint16_t));

static_assert(::foundation::diag::is_diagnostic_class_v<Health_Degraded>);
static_assert(std::is_trivially_copyable_v<HealthSnapshot>);
static_assert(std::is_trivially_destructible_v<HealthSnapshot>);
static_assert(sizeof(HealthDeltaEvent) <= 64);
static_assert(detail::monotone_count_members<EccCounters>() == 2);
static_assert(detail::monotone_count_members<DropCounters>() == 5);
static_assert(!std::is_constructible_v<CompositeHealthScorer<1, 2, 1>, HealthPolicy>,
              "the scorer is reached only through mint_topology_health");
static_assert(CtxFitsHealthMint<::fixy::ColdInitCtx>);
static_assert(!CtxFitsHealthMint<::fixy::BgDrainCtx>);
static_assert(CtxFitsHealthUpdate<::fixy::BgDrainCtx>);
static_assert(!CtxFitsHealthUpdate<::fixy::HotFgCtx>);

// A named scorer lends its events, and a temporary one does not.
template <class Owner>
concept LendsTransitionEvents = requires { std::declval<Owner>().transition_events(); };
static_assert(LendsTransitionEvents<CompositeHealthScorer<1, 2, 1> const&>
              && !LendsTransitionEvents<CompositeHealthScorer<1, 2, 1>>);

// The evidence table.  Each row gives how many samples of each source a peer gave, and
// the state that they prove.  The samples of a row are good ones, so a state that is not
// Healthy comes from what is missing.
namespace detail::evidence_check {

// The samples of the drop counters: the third kind has two samples with no packet and
// no drop between them.
enum class DropSamples : std::uint8_t {
    none,
    one,
    two_idle,
    two
};

constexpr ::fixy::FixedArray<DropSamples, 4> kDropSamples{DropSamples::none, DropSamples::one, DropSamples::two_idle,
                                                          DropSamples::two};

struct Evidence {
    bool has_heartbeat = false;
    bool has_thermal = false;
    std::uint8_t ecc_samples = 0;
    DropSamples drops = DropSamples::none;
    bool has_wear = false;
};

[[nodiscard]] constexpr ::fixy::BgDrainCtx grant_background() noexcept {
    return ::fixy::BgDrainCtx{::foundation::effects::testing::bg()};
}
[[nodiscard]] constexpr ::fixy::ColdInitCtx grant_init() noexcept {
    return ::fixy::ColdInitCtx{::foundation::effects::testing::init()};
}

// The peer of the table.
consteval cog::CogIdentity table_peer() {
    cog::CogIdentity peer{};
    peer.uuid = cog::Uuid{1, 2};
    return peer;
}

consteval DropCounters drops_after(std::uint64_t packets, std::uint64_t dropped, std::uint64_t sequence) {
    DropCounters counters{};
    counters.rx_packets.advance(packets);
    counters.rx_dropped.advance(dropped);
    counters.sequence = sequence;
    return counters;
}

// The state of a peer with the sources owned after evidence.
consteval HealthState state_after(Evidence const& evidence, HealthSources owned = each_health_source()) {
    auto scorer = mint_topology_health<::fixy::ColdInitCtx, 1, 2, 1>(grant_init());
    cog::CogIdentity const peer = table_peer();
    bool is_taken = scorer.declare_sources(grant_background(), peer, owned);
    if (evidence.has_heartbeat) is_taken = scorer.record_heartbeat(grant_background(), peer, 1000) && is_taken;
    if (evidence.has_thermal) {
        is_taken = scorer.update_thermal(grant_background(), peer, ThermalSample{.temperature_millicelsius = 40000})
                && is_taken;
    }
    for (std::uint64_t sample = 0; sample < evidence.ecc_samples; ++sample) {
        is_taken = scorer.update_ecc(grant_background(), peer, EccCounters{.sequence = sample}) && is_taken;
    }
    if (evidence.drops != DropSamples::none) {
        is_taken = scorer.update_drops(grant_background(), peer, drops_after(100, 0, 0)) && is_taken;
    }
    if (evidence.drops == DropSamples::two_idle || evidence.drops == DropSamples::two) {
        std::uint64_t const packets = evidence.drops == DropSamples::two ? 200 : 100;
        is_taken = scorer.update_drops(grant_background(), peer, drops_after(packets, 0, 1)) && is_taken;
    }
    if (evidence.has_wear)
        is_taken = scorer.update_wear(grant_background(), peer, WearSample{.used_ppm = 1000}) && is_taken;
    ::fixy::SequenceSource const sequences = ::fixy::mint_sequence_source(grant_init());
    HealthState const state = scorer.compute(peer, 1001, sequences).peek().state;
    return is_taken ? state : HealthState::Permanent;
}

constexpr Evidence kWhole{
    .has_heartbeat = true, .has_thermal = true, .ecc_samples = 2, .drops = DropSamples::two, .has_wear = true};

// One row for each source and each count of its samples, with the other sources whole.
static_assert(state_after(kWhole) == HealthState::Healthy);
static_assert(state_after(Evidence{}) == HealthState::Unknown);
static_assert(state_after(Evidence{false, true, 2, DropSamples::two, true}) == HealthState::Unknown);
static_assert(state_after(Evidence{true, false, 2, DropSamples::two, true}) == HealthState::Unknown);
static_assert(state_after(Evidence{true, true, 0, DropSamples::two, true}) == HealthState::Unknown);
static_assert(state_after(Evidence{true, true, 1, DropSamples::two, true}) == HealthState::Unknown);
static_assert(state_after(Evidence{true, true, 2, DropSamples::none, true}) == HealthState::Unknown);
static_assert(state_after(Evidence{true, true, 2, DropSamples::one, true}) == HealthState::Unknown);
static_assert(state_after(Evidence{true, true, 2, DropSamples::two_idle, true}) == HealthState::Unknown);
static_assert(state_after(Evidence{true, true, 2, DropSamples::two, false}) == HealthState::Unknown);

// Each of the 96 combinations: Healthy for the whole evidence, and Unknown for each
// other one.
consteval bool proves_only_whole_evidence() {
    for (unsigned heartbeat = 0; heartbeat < 2; ++heartbeat) {
        for (unsigned thermal = 0; thermal < 2; ++thermal) {
            for (std::uint8_t ecc = 0; ecc < 3; ++ecc) {
                for (DropSamples const drops : kDropSamples) {
                    for (unsigned wear = 0; wear < 2; ++wear) {
                        Evidence const evidence{heartbeat == 1, thermal == 1, ecc, drops, wear == 1};
                        bool const is_whole =
                            heartbeat == 1 && thermal == 1 && ecc == 2 && drops == DropSamples::two && wear == 1;
                        HealthState const expected = is_whole ? HealthState::Healthy : HealthState::Unknown;
                        if (state_after(evidence) != expected) return false;
                    }
                }
            }
        }
    }
    return true;
}
static_assert(proves_only_whole_evidence());

// A device with no wear sensor and no drop counter is Healthy without them, and a
// device with no source at all proves nothing.
consteval HealthSources sources_without_drops_and_wear() {
    HealthSources sources{};
    sources.set(HealthSource::Heartbeat);
    sources.set(HealthSource::Thermal);
    sources.set(HealthSource::Ecc);
    return sources;
}
static_assert(state_after(Evidence{true, true, 2, DropSamples::none, false}, sources_without_drops_and_wear())
              == HealthState::Healthy);
static_assert(state_after(Evidence{true, true, 1, DropSamples::none, false}, sources_without_drops_and_wear())
              == HealthState::Unknown);
static_assert(state_after(kWhole, HealthSources{}) == HealthState::Unknown);

// The sums of the counters stop at the largest value and never wrap to a small one.
constexpr std::uint64_t kMost = ::fixy::max_of<std::uint64_t>;
static_assert(
    joined(EccChange{.corrected = kMost, .uncorrected = kMost}, EccChange{.corrected = 1, .uncorrected = 1}).uncorrected
    == kMost);
static_assert(joined(DropChange{.packets = kMost, .dropped = 1}, DropChange{.packets = 2, .dropped = kMost}).packets
              == kMost);
static_assert(joined(DropChange{.packets = kMost, .dropped = 1}, DropChange{.packets = 2, .dropped = kMost}).dropped
              == kMost);
consteval DropCounters largest_drops() {
    DropCounters counters = drops_after(kMost, kMost, 1);
    counters.tx_packets.advance(kMost);
    counters.tx_dropped.advance(kMost);
    counters.rx_fifo_errors.advance(kMost);
    return counters;
}
static_assert(change_between(DropCounters{}, largest_drops()).packets == kMost);
static_assert(change_between(DropCounters{}, largest_drops()).dropped == kMost);

// The share of the drops: a link that got nothing gives no value, and drops with no
// packet give the whole million.
static_assert(drop_share_ppm(0, 0).is_none());
static_assert(drop_share_ppm(5000, 0) == ::fixy::some(std::uint32_t{1000000}));
static_assert(drop_share_ppm(0, 100) == ::fixy::some(std::uint32_t{0}));
static_assert(drop_share_ppm(1, 3) == ::fixy::some(std::uint32_t{250000}));

// The recovery of a bad peer, for a device with a temperature and a link.  Each reading is
// one temperature and the drops of a million packets, and each one gives a score:
//   40,000 with no drop   1000       82,000 with no drop    700
//   80,000 with no drop    750       89,000 with 100,000     25
struct Reading {
    std::int32_t millicelsius = 0;
    std::uint64_t dropped = 0;
};
constexpr Reading kPerfect{40000, 0};
constexpr Reading kMiddle{80000, 0};
constexpr Reading kSuspect{82000, 0};
constexpr Reading kTerrible{89000, 100000};

// The state of the peer after a compute for each reading.
template <class... Readings>
consteval HealthState state_after_readings(Readings... readings) {
    auto scorer = mint_topology_health<::fixy::ColdInitCtx, 1, 2, 8>(grant_init());
    cog::CogIdentity const peer = table_peer();
    HealthSources sources{};
    sources.set(HealthSource::Thermal);
    sources.set(HealthSource::Drops);
    bool is_taken = scorer.declare_sources(grant_background(), peer, sources)
                 && scorer.update_drops(grant_background(), peer, drops_after(0, 0, 0));
    ::fixy::SequenceSource const sequences = ::fixy::mint_sequence_source(grant_init());
    HealthState state = HealthState::Unknown;
    std::uint64_t count = 0;
    std::uint64_t dropped = 0;
    auto const read = [&](Reading reading) {
        ++count;
        dropped += reading.dropped;
        is_taken =
            scorer.update_thermal(grant_background(), peer,
                                  ThermalSample{.temperature_millicelsius = reading.millicelsius, .sequence = count})
            && scorer.update_drops(grant_background(), peer, drops_after(count * 1000000, dropped, count)) && is_taken;
        state = scorer.compute(peer, 1000, sequences).peek().state;
    };
    (read(readings), ...);
    return is_taken ? state : HealthState::Permanent;
}

// A peer that was never bad is Healthy at the middle score, and a bad peer keeps its state
// there.  It gets better only at a score of recovered_at_or_above.
static_assert(state_after_readings(kMiddle) == HealthState::Healthy);
static_assert(state_after_readings(kSuspect) == HealthState::Suspect);
static_assert(state_after_readings(kSuspect, kMiddle) == HealthState::Suspect);
static_assert(state_after_readings(kSuspect, kPerfect) == HealthState::Recovered);
static_assert(state_after_readings(kSuspect, kPerfect, kMiddle) == HealthState::Healthy);
static_assert(state_after_readings(kSuspect, kTerrible) == HealthState::Quarantined);
static_assert(state_after_readings(kTerrible) == HealthState::Quarantined);
static_assert(state_after_readings(kTerrible, kSuspect) == HealthState::Quarantined);
static_assert(state_after_readings(kTerrible, kMiddle) == HealthState::Quarantined);
static_assert(state_after_readings(kTerrible, kPerfect) == HealthState::Recovered);

}  // namespace detail::evidence_check

// The value 0 of the state is Unknown, and a default snapshot has no score.
static_assert(static_cast<std::uint8_t>(HealthState::Unknown) == 0);
static_assert(HealthSnapshot{}.state == HealthState::Unknown && HealthSnapshot{}.score.is_none());
static_assert(!std::is_default_constructible_v<HealthScore>, "a score comes from evidence or from a policy");

}  // namespace crucible::topology
