#pragma once

// The health of the peers of a node, from the samples that the node got.
//
// No evidence is not health
//   A peer has up to five sources: its heartbeat, its temperature, its ECC
//   counters, its drop counters and its wear.  The scorer needs a sample of each
//   source that the peer has and that the policy weighs.  While one is missing, the
//   score has no value.  The state is then the worst one that the samples prove
//   whatever the missing ones would say, and Unknown when they prove none.  So no
//   peer reads as healthy because nobody measured it.
//
//   A source with no sample yet and a source that the device does not have are two
//   facts.  A new peer has each source, so a missing sample shows.  declare_sources
//   states the sources of a device that has fewer, such as a port with no wear.
//   A policy that gives a source the weight 0 does not ask for it at any peer.  A
//   sample of such a source still counts when it shows a critical fault.
//
// Evidence of a source
//   A temperature and a wear level tell a fact at their first sample.  A counter
//   counts since the start of its device, so its first sample is only a baseline,
//   and the next ones tell what happened after it.  A counter that goes back comes
//   from a device that started again, so it is a new baseline.  A compute reads what
//   the counters counted since the last compute that gave a state, over each sample
//   after it.  Thus a compute that ends as Unknown loses no error.  Drop counters with
//   no packet and no drop in that time tell nothing about the link.  With drops and no
//   packet, the link lost everything.
//
// Grade of a snapshot
//   The grade is the age of the oldest sample that the score uses, in positions of
//   the sequence of the producer.  A compute makes no sample younger.  It reads the
//   suspicion value anew from the time, so that value has the position of the compute.
//
//   The scorer does not decide which grade is too old.  Its consumer does, because it
//   knows the period of its samples.  An old grade takes away good news only: Healthy
//   and Recovered count as Unknown then.  A bad state counts at each grade, because a
//   peer that died gives no more samples, and its old ones are the last word about it.

#include <crucible/cog/CogIdentity.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Mutation.h>
#include <fixy/Refined.h>
#include <fixy/Stale.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/diag/Tag.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/reflect/Instance.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace crucible::topology {

// foundation::core::enum_name_text gives the log spelling of both enums.
enum class HealthState : std::uint8_t {
    Unknown = 0,
    Healthy = 1,
    Suspect = 2,
    Quarantined = 3,
    Recovered = 4,
    Permanent = 5,
};

// A source of evidence about a peer.
enum class HealthSource : std::uint32_t {
    Heartbeat = 1u << 0,
    Thermal = 1u << 1,
    Ecc = 1u << 2,
    Drops = 1u << 3,
    Wear = 1u << 4,
};

using HealthSources = ::fixy::Bits<HealthSource>;

// Each source.
[[nodiscard]] constexpr HealthSources each_health_source() noexcept {
    HealthSources sources{};
    sources.set(HealthSource::Heartbeat);
    sources.set(HealthSource::Thermal);
    sources.set(HealthSource::Ecc);
    sources.set(HealthSource::Drops);
    sources.set(HealthSource::Wear);
    return sources;
}

enum class HealthIssue : std::uint32_t {
    PhiSuspect = 1u << 0,
    PhiQuarantine = 1u << 1,
    ThermalWarn = 1u << 2,
    ThermalCritical = 1u << 3,
    ClockDegraded = 1u << 4,
    CorrectedEccTrend = 1u << 5,
    UncorrectedEcc = 1u << 6,
    DropRateWarn = 1u << 7,
    DropRateCritical = 1u << 8,
    WearWarn = 1u << 9,
    WearCritical = 1u << 10,
    MissingSample = 1u << 11,
};

struct Health_Degraded : ::foundation::diag::tag_base {
    static constexpr ::foundation::diag::tag_text_literal name = "Health_Degraded";
    static constexpr ::foundation::diag::tag_text_literal description =
        "A Cog's composite health score crossed a configured risk threshold.";
    static constexpr ::foundation::diag::tag_text_literal remediation =
        "Route new work away from the Cog, preserve the transition event for "
        "postmortem, and let the later quarantine policy decide whether to "
        "isolate the Cog.";
};

using PositiveNanoseconds = ::fixy::Positive<std::uint64_t>;

class [[nodiscard]] PhiMilli {
    std::uint32_t value_ = 0;

public:
    constexpr PhiMilli() noexcept = default;
    explicit constexpr PhiMilli(std::uint32_t milli_phi) noexcept : value_{milli_phi} {}

    [[nodiscard]] constexpr std::uint32_t raw() const noexcept { return value_; }
    [[nodiscard]] constexpr double value() const noexcept { return static_cast<double>(value_) / 1000.0; }

    constexpr auto operator<=>(PhiMilli const&) const noexcept = default;
};

// The score of a peer, from 0 for a failed one to 1000 for a perfect one.  It has no
// default, so each score comes from evidence or from a policy.
class [[nodiscard]] HealthScore {
    std::uint16_t value_;

public:
    explicit constexpr HealthScore(std::uint16_t value) noexcept
        : value_{value > 1000u ? std::uint16_t{1000} : value} {}

    [[nodiscard]] static constexpr HealthScore perfect() noexcept { return HealthScore{1000}; }

    [[nodiscard]] constexpr std::uint16_t raw() const noexcept { return value_; }

    constexpr auto operator<=>(HealthScore const&) const noexcept = default;
};

struct HealthWeights {
    std::uint16_t phi = 350;
    std::uint16_t thermal = 180;
    std::uint16_t ecc = 220;
    std::uint16_t drop = 180;
    std::uint16_t wear = 70;
};

struct HealthPolicy {
    HealthWeights weights{};
    PhiMilli suspect_phi{4000};
    PhiMilli quarantine_phi{8000};
    HealthScore suspect_below{750};
    HealthScore quarantine_below{400};
    HealthScore recovered_at_or_above{900};
    PositiveNanoseconds expected_heartbeat_ns =
        ::fixy::mint_refined_constant<::fixy::positive, std::uint64_t{1000000000}>();
    std::int32_t thermal_warn_millicelsius = 80000;
    std::int32_t thermal_critical_millicelsius = 90000;
    std::uint8_t clock_degraded_pct = 10;
    std::uint32_t corrected_ecc_warn_delta = 10;
    std::uint32_t drop_warn_ppm = 1000;
    std::uint32_t drop_critical_ppm = 10000;
    std::uint32_t wear_warn_ppm = 800000;
    std::uint32_t wear_critical_ppm = 950000;
};

struct ThermalSample {
    std::int32_t temperature_millicelsius = 0;
    std::uint8_t clock_degraded_pct = 0;
    std::uint64_t sequence = 0;
};

using MonotoneCount = ::fixy::Monotonic<std::uint64_t>;

struct EccCounters {
    MonotoneCount corrected = ::fixy::mint_monotonic<std::uint64_t>(0);
    MonotoneCount uncorrected = ::fixy::mint_monotonic<std::uint64_t>(0);
    std::uint64_t sequence = 0;
};

struct DropCounters {
    MonotoneCount rx_packets = ::fixy::mint_monotonic<std::uint64_t>(0);
    MonotoneCount tx_packets = ::fixy::mint_monotonic<std::uint64_t>(0);
    MonotoneCount rx_dropped = ::fixy::mint_monotonic<std::uint64_t>(0);
    MonotoneCount tx_dropped = ::fixy::mint_monotonic<std::uint64_t>(0);
    MonotoneCount rx_fifo_errors = ::fixy::mint_monotonic<std::uint64_t>(0);
    std::uint64_t sequence = 0;
};

struct WearSample {
    std::uint32_t used_ppm = 0;
    std::uint64_t sequence = 0;
};

// The state of a peer at one compute.  A measure with no evidence has no value.
struct HealthSnapshot {
    cog::Uuid cog_uuid{};
    HealthState state = HealthState::Unknown;
    ::fixy::Option<HealthScore> score{};
    ::fixy::Option<PhiMilli> phi{};
    ::fixy::Bits<HealthIssue> issues{};
    // The sources that the score needs and that gave no evidence yet.
    HealthSources missing{};
    ::fixy::Option<std::uint32_t> drop_rate_ppm{};
    ::fixy::Option<std::uint32_t> wear_used_ppm{};
    std::uint64_t sequence = 0;
};

struct HealthDeltaEvent {
    cog::Uuid cog_uuid{};
    HealthState from = HealthState::Unknown;
    HealthState to = HealthState::Unknown;
    ::fixy::Option<HealthScore> score{};
    ::fixy::Bits<HealthIssue> issues{};
    std::uint64_t sequence = 0;
};

template <class Ctx>
concept CtxFitsHealthMint =
    ::foundation::effects::IsCtx<Ctx>
    && ::foundation::effects::CtxAdmits<Ctx, ::foundation::effects::Row<::foundation::effects::Effect::Init>>;

template <class Ctx>
concept CtxFitsHealthUpdate =
    ::foundation::effects::IsCtx<Ctx>
    && ::foundation::effects::CtxAdmits<Ctx, ::foundation::effects::Row<::foundation::effects::Effect::Bg>>;

namespace detail {

[[nodiscard]] constexpr std::uint32_t clamp_u32(std::uint64_t value, std::uint32_t hi) noexcept {
    return value > hi ? hi : static_cast<std::uint32_t>(value);
}

[[nodiscard]] constexpr std::uint32_t scale_ppm(std::uint64_t numerator, std::uint64_t denominator) noexcept {
    if (denominator == 0 || numerator == 0) {
        return 0;
    }
    std::uint64_t const quotient = numerator / denominator;
    std::uint64_t const remainder = numerator % denominator;
    constexpr std::uint64_t kScale = 1000000;
    if (quotient > ::fixy::max_of<std::uint32_t> / kScale) {
        return ::fixy::max_of<std::uint32_t>;
    }
    std::uint64_t const scaled_quotient = quotient * kScale;
    std::uint64_t const scaled_remainder = remainder > ::fixy::max_of<std::uint64_t> / kScale
                                             ? ::fixy::max_of<std::uint64_t>
                                             : (remainder * kScale) / denominator;
    if (scaled_quotient > ::fixy::max_of<std::uint32_t>
        || scaled_remainder > ::fixy::max_of<std::uint32_t> - scaled_quotient) {
        return ::fixy::max_of<std::uint32_t>;
    }
    return static_cast<std::uint32_t>(scaled_quotient + scaled_remainder);
}

// The weight of source in weights.
[[nodiscard]] constexpr std::uint16_t weight_of(HealthWeights const& weights, HealthSource source) noexcept {
    switch (source) {
        case HealthSource::Heartbeat:
            return weights.phi;
        case HealthSource::Thermal:
            return weights.thermal;
        case HealthSource::Ecc:
            return weights.ecc;
        case HealthSource::Drops:
            return weights.drop;
        case HealthSource::Wear:
            return weights.wear;
        default:
            return 0;
    }
}

// The five sources, for a walk over them.
inline constexpr ::fixy::FixedArray<HealthSource, 5> kHealthSources{
    HealthSource::Heartbeat, HealthSource::Thermal, HealthSource::Ecc, HealthSource::Drops, HealthSource::Wear};

// The sources of owned that weights gives a weight above zero: the ones that a score
// needs.
[[nodiscard]] constexpr HealthSources weighed_sources(HealthWeights const& weights, HealthSources owned) noexcept {
    HealthSources weighed{};
    for (HealthSource const source : kHealthSources) {
        if (owned.test(source) && weight_of(weights, source) != 0) weighed.set(source);
    }
    return weighed;
}

// The share of the drops in all that a link got between two samples, in parts of a
// million, or no value when it got nothing.  Drops with no packet give the whole
// million.
[[nodiscard]] constexpr ::fixy::Option<std::uint32_t> drop_share_ppm(std::uint64_t dropped,
                                                                     std::uint64_t packets) noexcept {
    std::uint64_t const all = ::fixy::saturating_add(dropped, packets);
    if (all == 0) return ::fixy::none;
    return ::fixy::some(scale_ppm(dropped, all));
}

[[nodiscard]] constexpr std::uint32_t risk_component(std::uint32_t risk, std::uint16_t weight) noexcept {
    std::uint64_t const weighted = static_cast<std::uint64_t>(clamp_u32(risk, 1000u)) * weight;
    return clamp_u32(weighted, ::fixy::max_of<std::uint32_t>);
}

// The index of the occupied slot that holds this peer, or no value.  One
// lookup serves the detector and the scorer.  Complexity: linear in the
// slots.
template <class Slot, std::size_t Count>
[[nodiscard]] constexpr ::fixy::Option<::fixy::Index<Count>>
find_peer_slot(::fixy::FixedArray<Slot, Count> const& slots, cog::Uuid const& uuid) noexcept {
    for (::fixy::Index<Count> const index : slots.indices()) {
        Slot const& slot = slots.at(index);
        if (slot.occupied && slot.peer.uuid == uuid) {
            return ::fixy::some(index);
        }
    }
    return ::fixy::none;
}

// The index of the slot of this peer, claimed from a free slot on first
// sight, or no value when each slot holds another peer.
template <class Slot, std::size_t Count>
[[nodiscard]] constexpr ::fixy::Option<::fixy::Index<Count>> claim_peer_slot(::fixy::FixedArray<Slot, Count>& slots,
                                                                             cog::CogIdentity const& peer) noexcept {
    ::fixy::Option<::fixy::Index<Count>> found = find_peer_slot(slots, peer.uuid);
    if (found.is_some()) {
        return found;
    }
    for (::fixy::Index<Count> const index : slots.indices()) {
        if (!slots.at(index).occupied) {
            slots.update(index, [&peer](Slot& slot) noexcept {
                slot.occupied = true;
                slot.peer = peer;
            });
            return ::fixy::some(index);
        }
    }
    return ::fixy::none;
}

template <class T>
concept IsMonotoneCount = ::foundation::reflect::IsInstanceOf<T, ^^::fixy::Monotonic>;

// The number of monotone counters in a counter struct.  A counter struct
// with none would make no_counter_behind vacuously true, so it is refused.
template <class Counters>
[[nodiscard]] consteval std::size_t monotone_count_members() noexcept {
    std::size_t count = 0;
    for (std::meta::info member :
         std::meta::nonstatic_data_members_of(^^Counters, std::meta::access_context::current())) {
        if (std::meta::extract<bool>(std::meta::substitute(^^IsMonotoneCount, {std::meta::type_of(member)}))) {
            ++count;
        }
    }
    return count;
}

// True when `sample` is a monotone counter behind its peer `stored`.  A
// member of another type is not a counter, and is never behind.
template <class Member>
[[nodiscard]] constexpr bool is_counter_behind(Member const& sample, Member const& stored) noexcept {
    if constexpr (IsMonotoneCount<Member>) {
        typename Member::comparator_type const goes_backward{};
        return goes_backward(sample.get(), stored.get());
    } else {
        return false;
    }
}

// True when no monotone counter in `sample` is behind its peer in
// `stored`.  The structured bindings take every member of the struct, so a
// counter added to the struct is checked with no second list to keep in step.
template <class Counters>
[[nodiscard]] constexpr bool no_counter_behind(Counters const& sample, Counters const& stored) noexcept {
    static_assert(monotone_count_members<Counters>() > 0,
                  "no_counter_behind needs a struct with at least one monotone counter");
    auto const& [... sample_members] = sample;
    auto const& [... stored_members] = stored;
    return !(is_counter_behind(sample_members, stored_members) || ...);
}

// The last sample of a source that tells a fact at its first sample, and its
// position in the sequence of the producer.
template <class Sample>
struct LevelTrack {
    ::fixy::Option<Sample> latest{};

    // Takes sample.  False for a sample that is older than the last one.
    [[nodiscard]] constexpr bool take(Sample const& sample) noexcept {
        if (is_older(sample.sequence)) return false;
        static_cast<void>(latest.replace(sample));
        return true;
    }

    [[nodiscard]] constexpr bool is_older(std::uint64_t sequence) const noexcept {
        return latest.match([sequence](Sample const& held) noexcept { return sequence < held.sequence; },
                            []() noexcept { return false; });
    }

    // The position of the last sample, or no value.
    [[nodiscard]] constexpr ::fixy::Option<std::uint64_t> position() const noexcept {
        return latest.match([](Sample const& held) noexcept { return ::fixy::some(held.sequence); },
                            []() noexcept { return ::fixy::Option<std::uint64_t>{}; });
    }
};

// What two counters of a source counted between two samples.
struct EccChange {
    std::uint64_t corrected = 0;
    std::uint64_t uncorrected = 0;
};

struct DropChange {
    std::uint64_t packets = 0;
    std::uint64_t dropped = 0;
};

// The change from before to after, two samples with no counter behind.  Each sum
// saturates, so counters of any size give no small change by a wrap.
[[nodiscard]] constexpr EccChange change_between(EccCounters const& before, EccCounters const& after) noexcept {
    return EccChange{.corrected = after.corrected.get() - before.corrected.get(),
                     .uncorrected = after.uncorrected.get() - before.uncorrected.get()};
}

[[nodiscard]] constexpr DropChange change_between(DropCounters const& before, DropCounters const& after) noexcept {
    return DropChange{.packets =
                          ::fixy::saturating_add<std::uint64_t>(after.rx_packets.get() - before.rx_packets.get(),
                                                                after.tx_packets.get() - before.tx_packets.get()),
                      .dropped = ::fixy::saturating_add<std::uint64_t>(
                          ::fixy::saturating_add<std::uint64_t>(after.rx_dropped.get() - before.rx_dropped.get(),
                                                                after.tx_dropped.get() - before.tx_dropped.get()),
                          after.rx_fifo_errors.get() - before.rx_fifo_errors.get())};
}

// The sum of two changes.
[[nodiscard]] constexpr EccChange joined(EccChange const& first, EccChange const& second) noexcept {
    return EccChange{.corrected = ::fixy::saturating_add(first.corrected, second.corrected),
                     .uncorrected = ::fixy::saturating_add(first.uncorrected, second.uncorrected)};
}

[[nodiscard]] constexpr DropChange joined(DropChange const& first, DropChange const& second) noexcept {
    return DropChange{.packets = ::fixy::saturating_add(first.packets, second.packets),
                      .dropped = ::fixy::saturating_add(first.dropped, second.dropped)};
}

// The last sample of a source that counts since the start of its device, and what the
// source counted since the last compute that gave a state.  With one sample, the track
// holds a baseline and no change.
//
// Samples can come faster than computes.  The change is thus a sum over each sample
// since that compute, and an error between two of them does not get lost.
template <class Counters, class Change>
struct CounterTrack {
    LevelTrack<Counters> last{};
    ::fixy::Option<Change> change{};
    // True when a compute gave a state from the change.  The next sample then starts a new
    // sum.  A compute with no sample after the last one reads the same change again.
    bool is_read = false;

    // Takes sample.  False for a sample that is not after the last one: one sample that
    // comes two times proves nothing about the time after it.  A counter behind its last
    // value comes from a device that started again.  The sample is then a new baseline,
    // and it adds nothing to the change.
    [[nodiscard]] constexpr bool take(Counters const& sample) noexcept {
        bool const is_after =
            last.latest.match([&sample](Counters const& held) noexcept { return sample.sequence > held.sequence; },
                              []() noexcept { return true; });
        if (!is_after) return false;
        if (is_read) static_cast<void>(change.take());
        is_read = false;
        ::fixy::Option<Counters> const held = last.latest.replace(sample);
        for (Counters const& prior : held) {
            if (!no_counter_behind(sample, prior)) continue;
            Change const step = change_between(prior, sample);
            change = ::fixy::some(change.match([&step](Change const& sum) noexcept { return joined(sum, step); },
                                               [&step]() noexcept { return step; }));
        }
        return true;
    }
};

// Internal to the scorer: it owns the only instance, and the scorer's
// mint is the only way to reach one.
template <std::size_t MaxPeers, std::size_t Window>
class PhiAccrualDetector : ::foundation::Pinned<PhiAccrualDetector<MaxPeers, Window>> {
    static_assert(MaxPeers > 0, "PhiAccrualDetector requires at least one peer slot");
    static_assert(Window >= 2, "PhiAccrualDetector needs at least two heartbeat intervals");

    // The ring of intervals fills from index 0, so the first count entries
    // hold the intervals that the slot saw.
    struct Slot {
        bool occupied = false;
        cog::CogIdentity peer{};
        ::fixy::FixedArray<std::uint64_t, Window> intervals{};
        std::uint16_t count = 0;
        ::fixy::Index<Window> next = ::fixy::index<0>();
        // The time of the last heartbeat.  has_heartbeat is false before the first one.
        bool has_heartbeat = false;
        MonotoneCount last_heartbeat_ns = ::fixy::mint_monotonic<std::uint64_t>(0);
        MonotoneCount sequence = ::fixy::mint_monotonic<std::uint64_t>(0);
    };

    ::fixy::FixedArray<Slot, MaxPeers> slots_{};
    HealthPolicy policy_{};

    // The natural logarithm of 10, the double nearest to it.
    static constexpr double kLn10 = 2.302585092994045684017991454684364208;

    // Complexity: linear in the intervals of the slot.
    [[nodiscard]] constexpr std::uint64_t mean_interval_ns(Slot const& slot) const noexcept {
        if (slot.count == 0) {
            return policy_.expected_heartbeat_ns.value();
        }
        std::uint64_t total = 0;
        std::uint16_t summed = 0;
        for (std::uint64_t const interval : slot.intervals) {
            if (summed == slot.count) {
                break;
            }
            ++summed;
            if (interval > ::fixy::max_of<std::uint64_t> - total) {
                total = ::fixy::max_of<std::uint64_t>;
            } else {
                total += interval;
            }
        }
        std::uint64_t const mean = total / slot.count;
        return mean == 0 ? std::uint64_t{1} : mean;
    }

public:
    explicit constexpr PhiAccrualDetector(HealthPolicy policy) noexcept : policy_{policy} {}

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsHealthUpdate<Ctx>
    [[nodiscard]] constexpr bool record_heartbeat(Ctx const&, cog::CogIdentity const& peer, std::uint64_t observed_ns,
                                                  std::uint64_t sequence) noexcept {
        return claim_peer_slot(slots_, peer)
            .match(
                [&](::fixy::Index<MaxPeers> index) {
                    return slots_.update(index, [observed_ns, sequence](Slot& slot) noexcept {
                        return record_heartbeat_in(slot, observed_ns, sequence);
                    });
                },
                [] { return false; });
    }

    // The suspicion value of peer at now_ns, or no value for a peer that never gave a
    // heartbeat.  A time before the last heartbeat by more than one expected period comes
    // from a clock that went back, and it gives no value too.  A clock that stands still is
    // not found: the time since the heartbeat then stays small, so a dead peer keeps its
    // value.  The caller gives a clock that runs.
    [[nodiscard]] constexpr ::fixy::Option<PhiMilli> suspicion_phi(cog::CogIdentity const& peer,
                                                                   std::uint64_t now_ns) const noexcept {
        return find_peer_slot(slots_, peer.uuid).and_then([&](::fixy::Index<MaxPeers> index) {
            Slot const& slot = slots_.at(index);
            if (!slot.has_heartbeat) return ::fixy::Option<PhiMilli>{};
            std::uint64_t const before_heartbeat = ::fixy::saturating_sub(slot.last_heartbeat_ns.get(), now_ns);
            if (before_heartbeat > policy_.expected_heartbeat_ns.value()) return ::fixy::Option<PhiMilli>{};
            return ::fixy::some(suspicion_phi_of(slot, now_ns));
        });
    }

private:
    [[nodiscard]] static constexpr bool record_heartbeat_in(Slot& slot, std::uint64_t observed_ns,
                                                            std::uint64_t sequence) noexcept {
        std::uint64_t const prior = slot.last_heartbeat_ns.get();
        if (observed_ns < prior) {
            return false;
        }
        if (slot.has_heartbeat && observed_ns > prior) {
            slot.intervals.set(slot.next, observed_ns - prior);
            slot.next = slot.next.next_cyclic();
            if (slot.count < Window) {
                ++slot.count;
            }
        }
        slot.has_heartbeat = true;
        slot.last_heartbeat_ns.advance(observed_ns);
        static_cast<void>(slot.sequence.try_advance(sequence));
        return true;
    }

    [[nodiscard]] constexpr PhiMilli suspicion_phi_of(Slot const& slot, std::uint64_t now_ns) const noexcept {
        std::uint64_t const last = slot.last_heartbeat_ns.get();
        if (now_ns <= last) {
            return PhiMilli{0};
        }

        double const delay = static_cast<double>(now_ns - last);
        double const mean = static_cast<double>(mean_interval_ns(slot));
        double const phi = delay / (mean * kLn10);
        if (!(phi > 0.0)) {
            return PhiMilli{0};
        }
        double const scaled = phi * 1000.0;
        double const milli = 1000000.0 < scaled ? 1000000.0 : scaled;
        return PhiMilli{static_cast<std::uint32_t>(milli)};
    }
};

}  // namespace detail

template <std::size_t MaxPeers, std::size_t Window, std::size_t MaxEvents>
class CompositeHealthScorer;

// The only door into a scorer.  An Init-row context mints it; a
// background worker then feeds it samples.
template <class Ctx, std::size_t MaxPeers, std::size_t Window = 32, std::size_t MaxEvents = MaxPeers * 4>
    requires CtxFitsHealthMint<Ctx>
[[nodiscard]] constexpr CompositeHealthScorer<MaxPeers, Window, MaxEvents>
mint_topology_health(Ctx const&, HealthPolicy policy = {}) noexcept;

template <std::size_t MaxPeers, std::size_t Window, std::size_t MaxEvents>
class CompositeHealthScorer : ::foundation::Pinned<CompositeHealthScorer<MaxPeers, Window, MaxEvents>> {
    static_assert(MaxEvents > 0, "CompositeHealthScorer needs an event ring");

    struct Slot {
        bool occupied = false;
        cog::CogIdentity peer{};
        // The sources that the peer has.
        HealthSources sources = each_health_source();
        HealthState state = HealthState::Unknown;
        // The last state other than Unknown, from which a recovery is judged.
        HealthState known_state = HealthState::Unknown;
        HealthSnapshot last_snapshot{};
        detail::LevelTrack<ThermalSample> thermal{};
        detail::CounterTrack<EccCounters, detail::EccChange> ecc{};
        detail::CounterTrack<DropCounters, detail::DropChange> drops{};
        detail::LevelTrack<WearSample> wear{};
        MonotoneCount transition_count = ::fixy::mint_monotonic<std::uint64_t>(0);
    };

    ::fixy::FixedArray<Slot, MaxPeers> slots_{};
    ::fixy::FixedArray<HealthDeltaEvent, MaxEvents> events_{};
    ::fixy::Index<MaxEvents> next_event_ = ::fixy::index<0>();
    std::uint16_t event_count_ = 0;
    HealthPolicy policy_{};
    detail::PhiAccrualDetector<MaxPeers, Window> phi_;

    template <class Ctx, std::size_t Peers, std::size_t W, std::size_t Events>
        requires CtxFitsHealthMint<Ctx>
    friend constexpr CompositeHealthScorer<Peers, W, Events> mint_topology_health(Ctx const&,
                                                                                  HealthPolicy policy) noexcept;

    explicit constexpr CompositeHealthScorer(HealthPolicy policy) noexcept : policy_{policy}, phi_{policy} {}

    // The index of the slot of this peer, or no value when each slot holds
    // another peer.
    [[nodiscard]] constexpr ::fixy::Option<::fixy::Index<MaxPeers>> claim(cog::CogIdentity const& peer) noexcept {
        ::fixy::Option<::fixy::Index<MaxPeers>> claimed = detail::claim_peer_slot(slots_, peer);
        for (::fixy::Index<MaxPeers> const index : claimed) {
            slots_.update(index, [uuid = peer.uuid](Slot& slot) noexcept { slot.last_snapshot.cog_uuid = uuid; });
        }
        return claimed;
    }

    // The snapshot for a peer the scorer has no slot for: unknown, with each source
    // missing.  No sample of the peer exists, so the snapshot has the infinite grade.
    [[nodiscard]] static constexpr ::fixy::Stale<HealthSnapshot>
    missing_snapshot(cog::CogIdentity const& peer, ::fixy::SequenceSource const& sequences) noexcept {
        HealthSnapshot missing{};
        missing.cog_uuid = peer.uuid;
        missing.issues.set(HealthIssue::MissingSample);
        missing.missing = each_health_source();
        missing.sequence = sequences.stamp().position();
        return ::fixy::Stale<HealthSnapshot>::at_infinity(missing);
    }

    // The position of the oldest sample of slot that the score uses (the grade of a
    // snapshot), or no value when it uses none.
    [[nodiscard]] constexpr ::fixy::Option<std::uint64_t> oldest_position(Slot const& slot) const noexcept {
        HealthSources const used = detail::weighed_sources(policy_.weights, slot.sources);
        ::fixy::Option<std::uint64_t> oldest{};
        auto const take = [&used, &oldest](HealthSource source, ::fixy::Option<std::uint64_t> position) noexcept {
            if (!used.test(source)) return;
            for (std::uint64_t const sampled : position) {
                oldest = ::fixy::some(
                    oldest.match([sampled](std::uint64_t held) noexcept { return ::fixy::min(held, sampled); },
                                 [sampled]() noexcept { return sampled; }));
            }
        };
        // The last compute read the suspicion value, so its position is the one of the value.
        take(HealthSource::Heartbeat,
             slot.last_snapshot.phi.match(
                 [position = slot.last_snapshot.sequence](PhiMilli) noexcept { return ::fixy::some(position); },
                 []() noexcept { return ::fixy::Option<std::uint64_t>{}; }));
        take(HealthSource::Thermal, slot.thermal.position());
        take(HealthSource::Ecc, slot.ecc.last.position());
        take(HealthSource::Drops, slot.drops.last.position());
        take(HealthSource::Wear, slot.wear.position());
        return oldest;
    }

    // The last snapshot of the slot, at the grade of its oldest sample: the
    // distance from the position of the sample to the current position of
    // the source.  A sample of a position that the source has not reached
    // has the infinite grade, and so has a slot with no sample.
    [[nodiscard]] constexpr ::fixy::Stale<HealthSnapshot>
    graded_last_snapshot(Slot const& slot, ::fixy::SequenceSource const& sequences) const noexcept {
        return oldest_position(slot)
            .and_then([&sequences](std::uint64_t position) noexcept { return sequences.stamp_at(position); })
            .match(
                [&](::fixy::SequenceStamp sampled) {
                    return ::fixy::Stale<HealthSnapshot>::at(slot.last_snapshot, sequences, sampled);
                },
                [&] { return ::fixy::Stale<HealthSnapshot>::at_infinity(slot.last_snapshot); });
    }

    // Puts a transition event in the next slot of the ring of events.
    constexpr void push_event(HealthDeltaEvent const& event) noexcept {
        events_.set(next_event_, event);
        next_event_ = next_event_.next_cyclic();
        if (event_count_ < MaxEvents) {
            ++event_count_;
        }
    }

    using Issues = ::fixy::Bits<HealthIssue>;

    // The risk of a source is a value from 0 to 1000, or no value for no evidence.
    using Risk = ::fixy::Option<std::uint32_t>;

    // The risk of a suspicion value.
    [[nodiscard]] constexpr std::uint32_t phi_risk(PhiMilli phi, Issues& issues) const noexcept {
        if (phi.raw() >= policy_.quarantine_phi.raw()) {
            issues.set(HealthIssue::PhiQuarantine);
        } else if (phi.raw() >= policy_.suspect_phi.raw()) {
            issues.set(HealthIssue::PhiSuspect);
        }
        std::uint32_t const quarantine_milli = ::fixy::max(policy_.quarantine_phi.raw(), std::uint32_t{1});
        return detail::clamp_u32((std::uint64_t{phi.raw()} * 1000u) / quarantine_milli, 1000u);
    }

    [[nodiscard]] constexpr std::uint32_t thermal_risk(ThermalSample const& thermal, Issues& issues) const noexcept {
        std::uint32_t risk = 0;
        if (thermal.temperature_millicelsius >= policy_.thermal_critical_millicelsius) {
            issues.set(HealthIssue::ThermalCritical);
            risk = 1000;
        } else if (thermal.temperature_millicelsius >= policy_.thermal_warn_millicelsius) {
            issues.set(HealthIssue::ThermalWarn);
            auto const delta =
                static_cast<std::uint32_t>(thermal.temperature_millicelsius - policy_.thermal_warn_millicelsius);
            auto const thermal_band = policy_.thermal_critical_millicelsius - policy_.thermal_warn_millicelsius;
            auto const span = static_cast<std::uint32_t>(thermal_band < 1 ? 1 : thermal_band);
            risk = detail::clamp_u32(500u + detail::clamp_u32((static_cast<std::uint64_t>(delta) * 500u) / span, 500u),
                                     1000u);
        }
        if (thermal.clock_degraded_pct >= policy_.clock_degraded_pct) {
            issues.set(HealthIssue::ClockDegraded);
            std::uint32_t const clock_risk =
                detail::clamp_u32(static_cast<std::uint32_t>(thermal.clock_degraded_pct) * 10u, 1000u);
            risk = risk < clock_risk ? clock_risk : risk;
        }
        return risk;
    }

    // The risk of the errors that the counters counted.
    [[nodiscard]] constexpr std::uint32_t ecc_risk(detail::EccChange const& change, Issues& issues) const noexcept {
        if (change.uncorrected != 0) {
            issues.set(HealthIssue::UncorrectedEcc);
            return 1000;
        }
        if (change.corrected >= policy_.corrected_ecc_warn_delta) {
            issues.set(HealthIssue::CorrectedEccTrend);
            // The sum saturates in 64 bits before the clamp.  A delta of any
            // size then gives the maximum risk, and no wrap gives a low one.
            std::uint64_t const trend_risk = ::fixy::saturating_add<std::uint64_t>(
                400u, ::fixy::saturating_mul<std::uint64_t>(change.corrected, 10u));
            return detail::clamp_u32(trend_risk, 1000u);
        }
        return 0;
    }

    [[nodiscard]] constexpr std::uint32_t drop_risk(std::uint32_t drop_ppm, Issues& issues) const noexcept {
        if (drop_ppm >= policy_.drop_critical_ppm) {
            issues.set(HealthIssue::DropRateCritical);
            return 1000;
        }
        if (drop_ppm >= policy_.drop_warn_ppm) {
            issues.set(HealthIssue::DropRateWarn);
            std::uint32_t const drop_band = policy_.drop_critical_ppm - policy_.drop_warn_ppm;
            std::uint32_t const span = drop_band == 0 ? 1u : drop_band;
            return detail::clamp_u32(400u + ((drop_ppm - policy_.drop_warn_ppm) * 600u) / span, 1000u);
        }
        return 0;
    }

    [[nodiscard]] constexpr std::uint32_t wear_risk(WearSample const& wear, Issues& issues) const noexcept {
        if (wear.used_ppm >= policy_.wear_critical_ppm) {
            issues.set(HealthIssue::WearCritical);
            return 1000;
        }
        if (wear.used_ppm >= policy_.wear_warn_ppm) {
            issues.set(HealthIssue::WearWarn);
            std::uint32_t const wear_band = policy_.wear_critical_ppm - policy_.wear_warn_ppm;
            std::uint32_t const span = wear_band == 0 ? 1u : wear_band;
            return detail::clamp_u32(300u + ((wear.used_ppm - policy_.wear_warn_ppm) * 700u) / span, 1000u);
        }
        return 0;
    }

    // The sum of the risks of the sources that a score needs.  A source with no
    // evidence counts as no risk in best_score, so no evidence that comes later can
    // give a higher score than best_score.
    struct RiskSum {
        HealthSources needed{};
        HealthSources missing{};
        std::uint64_t weighted = 0;
        std::uint32_t weight = 0;

        constexpr void add(HealthSource source, HealthWeights const& weights, Risk risk) noexcept {
            if (!needed.test(source)) return;
            std::uint16_t const source_weight = detail::weight_of(weights, source);
            weight += source_weight;
            risk.match([this, source_weight](
                           std::uint32_t value) noexcept { weighted += detail::risk_component(value, source_weight); },
                       [this, source]() noexcept { missing.set(source); });
        }

        [[nodiscard]] constexpr HealthScore best_score() const noexcept {
            std::uint64_t const risk = weight == 0 ? 0 : weighted / weight;
            return HealthScore{static_cast<std::uint16_t>(1000u - detail::clamp_u32(risk, 1000u))};
        }
    };

    // The state that the evidence of snapshot proves.  best is the highest score that
    // the missing sources leave open.  A bad state needs only the evidence for it, and
    // Healthy and Recovered need a score.
    //
    // A bad peer keeps its bad state until its score reaches recovered_at_or_above, so a
    // score between the two limits does not switch it back and forth.  It can get worse
    // before that, and it cannot get better.
    [[nodiscard]] constexpr HealthState next_state(HealthState known, HealthSnapshot const& snapshot,
                                                   HealthScore best) const noexcept {
        if (known == HealthState::Permanent) {
            return HealthState::Permanent;
        }
        if (snapshot.issues.test(HealthIssue::UncorrectedEcc) || snapshot.issues.test(HealthIssue::ThermalCritical)
            || snapshot.issues.test(HealthIssue::WearCritical)) {
            return HealthState::Permanent;
        }
        if (snapshot.issues.test(HealthIssue::PhiQuarantine) || best.raw() < policy_.quarantine_below.raw()) {
            return HealthState::Quarantined;
        }
        bool const is_suspect =
            snapshot.issues.test(HealthIssue::PhiSuspect) || best.raw() < policy_.suspect_below.raw();
        bool const was_bad = known == HealthState::Suspect || known == HealthState::Quarantined;
        if (was_bad && (is_suspect || best.raw() < policy_.recovered_at_or_above.raw())) {
            return known;
        }
        if (is_suspect) {
            return HealthState::Suspect;
        }
        if (snapshot.score.is_none()) {
            return HealthState::Unknown;
        }
        return was_bad ? HealthState::Recovered : HealthState::Healthy;
    }

public:
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsHealthUpdate<Ctx>
    [[nodiscard]] constexpr bool record_heartbeat(Ctx const& ctx, cog::CogIdentity const& peer,
                                                  std::uint64_t observed_ns, std::uint64_t sequence = 0) noexcept {
        return phi_.record_heartbeat(ctx, peer, observed_ns, sequence) && claim(peer).is_some();
    }

    // States the sources that the device of peer has.  A source that it does not have
    // is no missing sample, and the score weighs the others alone.  False when each
    // slot holds another peer.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsHealthUpdate<Ctx>
    [[nodiscard]] constexpr bool declare_sources(Ctx const&, cog::CogIdentity const& peer,
                                                 HealthSources sources) noexcept {
        return claim(peer).match(
            [&](::fixy::Index<MaxPeers> index) {
                slots_.update(index, [sources](Slot& slot) noexcept { slot.sources = sources; });
                return true;
            },
            [] { return false; });
    }

    // Each update gives false for a sample that is older than the last one of its
    // source, and when each slot holds another peer.  A counter sample must be after the
    // last one, so the same position gives false too.  The positions of two sources are
    // independent.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsHealthUpdate<Ctx>
    [[nodiscard]] constexpr bool update_thermal(Ctx const&, cog::CogIdentity const& peer,
                                                ThermalSample sample) noexcept {
        return claim(peer).match(
            [&](::fixy::Index<MaxPeers> index) {
                return slots_.update(index, [&sample](Slot& slot) noexcept { return slot.thermal.take(sample); });
            },
            [] { return false; });
    }

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsHealthUpdate<Ctx>
    [[nodiscard]] constexpr bool update_ecc(Ctx const&, cog::CogIdentity const& peer, EccCounters sample) noexcept {
        return claim(peer).match(
            [&](::fixy::Index<MaxPeers> index) {
                return slots_.update(index, [&sample](Slot& slot) noexcept { return slot.ecc.take(sample); });
            },
            [] { return false; });
    }

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsHealthUpdate<Ctx>
    [[nodiscard]] constexpr bool update_drops(Ctx const&, cog::CogIdentity const& peer, DropCounters sample) noexcept {
        return claim(peer).match(
            [&](::fixy::Index<MaxPeers> index) {
                return slots_.update(index, [&sample](Slot& slot) noexcept { return slot.drops.take(sample); });
            },
            [] { return false; });
    }

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsHealthUpdate<Ctx>
    [[nodiscard]] constexpr bool update_wear(Ctx const&, cog::CogIdentity const& peer, WearSample sample) noexcept {
        if (sample.used_ppm > 1000000u) {
            return false;
        }
        return claim(peer).match(
            [&](::fixy::Index<MaxPeers> index) {
                return slots_.update(index, [&sample](Slot& slot) noexcept { return slot.wear.take(sample); });
            },
            [] { return false; });
    }

    // The score of the peer at now_ns and at the current position of the
    // source.  The caller owns the source of the positions of the samples,
    // and only that source grades a snapshot.
    [[nodiscard]] constexpr ::fixy::Stale<HealthSnapshot> compute(cog::CogIdentity const& peer, std::uint64_t now_ns,
                                                                  ::fixy::SequenceSource const& sequences) noexcept {
        return claim(peer).match(
            [&](::fixy::Index<MaxPeers> index) {
                // The body reads the scorer through a const reference and
                // gives out the step.  The scorer writes its ring of events
                // after the update.
                CompositeHealthScorer const& scorer = *this;
                HealthStep const step = slots_.update(index, [&scorer, &peer, now_ns, &sequences](Slot& slot) noexcept {
                    return scorer.compute_in(slot, peer, now_ns, sequences);
                });
                step.event.match([this](HealthDeltaEvent event) noexcept { push_event(event); }, [] noexcept {});
                return step.graded;
            },
            [&] { return missing_snapshot(peer, sequences); });
    }

    [[nodiscard]] constexpr ::fixy::Stale<HealthSnapshot>
    current(cog::CogIdentity const& peer, ::fixy::SequenceSource const& sequences) const noexcept {
        return detail::find_peer_slot(slots_, peer.uuid)
            .match([&](::fixy::Index<MaxPeers> index) { return graded_last_snapshot(slots_.at(index), sequences); },
                   [&] { return missing_snapshot(peer, sequences); });
    }

    // The events in the order of their slots in the ring.
    [[nodiscard]] constexpr ::fixy::View<HealthDeltaEvent const> transition_events() const& noexcept {
        return events_.view().window(0, event_count_).value_or(::fixy::View<HealthDeltaEvent const>{});
    }
    void transition_events() const&& = delete(CRUCIBLE_TEMPORARY_LENDER_REFUSAL);

    [[nodiscard]] constexpr std::uint16_t transition_event_count() const noexcept { return event_count_; }

private:
    // One step of the score of a peer: the graded snapshot, and the
    // transition event of a change of state.
    struct HealthStep {
        ::fixy::Stale<HealthSnapshot> graded;
        ::fixy::Option<HealthDeltaEvent> event;
    };

    // The score of the peer of slot at now_ns.  A change of state gives a
    // transition event, which the caller puts in the ring.
    [[nodiscard]] constexpr HealthStep compute_in(Slot& slot, cog::CogIdentity const& peer, std::uint64_t now_ns,
                                                  ::fixy::SequenceSource const& sequences) const noexcept {
        Issues issues{};
        ::fixy::Option<PhiMilli> const phi = phi_.suspicion_phi(peer, now_ns);
        ::fixy::Option<std::uint32_t> const drop_ppm = slot.drops.change.match(
            [](detail::DropChange const& change) noexcept {
                return detail::drop_share_ppm(change.dropped, change.packets);
            },
            []() noexcept { return ::fixy::Option<std::uint32_t>{}; });
        ::fixy::Option<std::uint32_t> const wear_ppm =
            slot.wear.latest.match([](WearSample const& wear) noexcept { return ::fixy::some(wear.used_ppm); },
                                   []() noexcept { return ::fixy::Option<std::uint32_t>{}; });

        RiskSum sum{.needed = detail::weighed_sources(policy_.weights, slot.sources)};
        sum.add(HealthSource::Heartbeat, policy_.weights,
                phi.match([&](PhiMilli value) noexcept { return Risk::some(phi_risk(value, issues)); },
                          []() noexcept { return Risk{}; }));
        sum.add(HealthSource::Thermal, policy_.weights,
                slot.thermal.latest.match(
                    [&](ThermalSample const& thermal) noexcept { return Risk::some(thermal_risk(thermal, issues)); },
                    []() noexcept { return Risk{}; }));
        sum.add(HealthSource::Ecc, policy_.weights,
                slot.ecc.change.match(
                    [&](detail::EccChange const& change) noexcept { return Risk::some(ecc_risk(change, issues)); },
                    []() noexcept { return Risk{}; }));
        sum.add(HealthSource::Drops, policy_.weights,
                drop_ppm.match([&](std::uint32_t rate) noexcept { return Risk::some(drop_risk(rate, issues)); },
                               []() noexcept { return Risk{}; }));
        sum.add(
            HealthSource::Wear, policy_.weights,
            slot.wear.latest.match([&](WearSample const& wear) noexcept { return Risk::some(wear_risk(wear, issues)); },
                                   []() noexcept { return Risk{}; }));
        bool const has_each = sum.missing.none() && !sum.needed.none();
        if (!has_each) issues.set(HealthIssue::MissingSample);

        HealthScore const best = sum.best_score();
        HealthSnapshot snapshot{
            .cog_uuid = peer.uuid,
            .state = slot.state,
            .score = has_each ? ::fixy::some(best) : ::fixy::Option<HealthScore>{},
            .phi = phi,
            .issues = issues,
            .missing = sum.missing,
            .drop_rate_ppm = drop_ppm,
            .wear_used_ppm = wear_ppm,
            .sequence = sequences.stamp().position(),
        };
        HealthState const new_state = next_state(slot.known_state, snapshot, best);
        snapshot.state = new_state;
        if (new_state != HealthState::Unknown) {
            slot.known_state = new_state;
            slot.ecc.is_read = true;
            slot.drops.is_read = true;
        }
        ::fixy::Option<HealthDeltaEvent> event{::fixy::none};
        if (new_state != slot.state) {
            event = ::fixy::Option<HealthDeltaEvent>::some(HealthDeltaEvent{
                .cog_uuid = slot.peer.uuid,
                .from = slot.state,
                .to = new_state,
                .score = snapshot.score,
                .issues = snapshot.issues,
                .sequence = snapshot.sequence,
            });
            slot.transition_count.bump();
            slot.state = new_state;
        }
        slot.last_snapshot = snapshot;
        return HealthStep{.graded = graded_last_snapshot(slot, sequences), .event = event};
    }
};

template <class Ctx, std::size_t MaxPeers, std::size_t Window, std::size_t MaxEvents>
    requires CtxFitsHealthMint<Ctx>
[[nodiscard]] constexpr CompositeHealthScorer<MaxPeers, Window, MaxEvents>
mint_topology_health(Ctx const&, HealthPolicy policy) noexcept {
    return CompositeHealthScorer<MaxPeers, Window, MaxEvents>{policy};
}

}  // namespace crucible::topology
