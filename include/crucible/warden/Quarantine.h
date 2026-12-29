#pragma once

// The policy consumes health snapshots, failure classifications and
// probe outcomes that were scored elsewhere, and it decides a state
// for each Cog. It has no side effects of its own: it evicts nobody
// from the mesh, rewrites no routing table, schedules no probe and
// persists nothing. A caller acts on the state it reports. Removing a
// Cog permanently additionally requires operator authority, carried as
// a permission token.
//
// No news is not good news. A Cog that no fact named is Unknown and
// gets no work, and so is a Cog whose facts never proved a state. A
// snapshot with no evidence changes no state: the policy keeps what
// it knew and signals NoHealthData. A good snapshot whose oldest
// sample is older than the configuration admits is no evidence
// either. A bad snapshot counts at each age, because a Cog that died
// gives no more samples.
//
// A Cog that falls silent loses its work, also when no event comes. A
// state that admits work stands only for most_silence_ns after the
// last fact that proved it. So each read names its time, and a silent
// Cog reads as Unknown. The bound is a time and not a count of
// positions, because the positions stop with their producer. It counts
// in both directions: a clock that went back by more than the bound
// proves nothing about the time since the fact. A smaller step back,
// such as a read that took its time before the fact, keeps the state.
// A clock that stands still is not found, because no time then passes.
//
// A load rises only to the load that a proof names. Two facts prove.
// A snapshot that is young enough and has a score proves the state that
// it gives. Another bad snapshot is only a suspicion, because a Cog
// that died gives its last sample for ever. A link that fails in one
// direction is a suspicion too. A suspicion takes load from a Healthy
// Cog, and it gives none. And recovery_probe_count passed probes in a
// row prove that the Cog answers. That is worth the canary load and
// never more, so it makes an Unknown or a Quarantined Cog Recovered,
// and it holds a Cog with no health data at Recovered.
//
// The probes are also the way back for a Cog with no work. An idle link
// passes no packet, so its scorer proves nothing, and with no load no
// packet comes. Thus a caller probes each Cog, also a new one, more
// often than most_silence_ns. The canary load then gives the packets
// that prove the Cog Healthy.

#include <crucible/cog/CogIdentity.h>
#include <crucible/observe/SyntheticProbe.h>
#include <crucible/topology/AsymmetricFailure.h>
#include <crucible/topology/Health.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Mutation.h>
#include <fixy/Refined.h>
#include <fixy/Stale.h>
#include <foundation/Pinned.h>
#include <foundation/diag/Tag.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible::warden {

// foundation::core::enum_name_text gives the log spelling of a state and
// of a signal.
enum class QuarantineState : std::uint8_t {
    Unknown = 0,
    Healthy = 1,
    Suspect = 2,
    Quarantined = 3,
    Recovered = 4,
    Permanent = 5,
};

enum class QuarantineSignal : std::uint32_t {
    HealthSuspect = 1u << 0,
    HealthQuarantine = 1u << 1,
    CriticalHealthIssue = 1u << 2,
    AsymmetricSuspect = 1u << 3,
    AsymmetricDead = 1u << 4,
    RecoveryProbePassed = 1u << 5,
    RecoveryProbeFailed = 1u << 6,
    RecoveryThresholdMet = 1u << 7,
    PermanentTimerElapsed = 1u << 8,
    PermanentRequiresOperator = 1u << 9,
    OperatorOverride = 1u << 10,
    NoHealthData = 1u << 11,
};

struct QuarantineTransition : ::foundation::diag::tag_base {
    static constexpr ::foundation::diag::tag_text_literal name = "QuarantineTransition";
    static constexpr ::foundation::diag::tag_text_literal description =
        "A Cog changed quarantine/routing-admission state.";
    static constexpr ::foundation::diag::tag_text_literal remediation =
        "Preserve the transition event, stop routing new work to Quarantined "
        "or Permanent Cogs, and require operator authority for Permanent.";
};

namespace quarantine_tag {

// The authority of an operator to force a state.  A root of this tag is
// that authority, so the row names Init.  Only a startup context mints
// the root, and each split, share and handoff of the token needs a
// context that owns Init.  The hot foreground, a background drain and a
// test runner cannot mint it.
struct OperatorOverride {
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::Init>;
};

}  // namespace quarantine_tag

using PositiveRecoveryProbeCount = ::fixy::Positive<std::uint16_t>;
using PositiveNanoseconds = ::fixy::Positive<std::uint64_t>;

struct QuarantineConfig {
    topology::HealthScore suspect_at_or_below{900};
    topology::HealthScore quarantine_at_or_below{500};
    PositiveRecoveryProbeCount recovery_probe_count =
        ::fixy::mint_refined_constant<::fixy::positive, std::uint16_t{100}>();
    PositiveNanoseconds permanent_after_ns =
        ::fixy::mint_refined_constant<::fixy::positive, std::uint64_t{3600000000000ull}>();
    std::uint32_t canary_load_ppm = 10000;
    // The largest grade of a good health snapshot that the policy believes: the
    // positions between its oldest sample and its producer.  The caller knows how many
    // positions one round of samples takes, so the caller sets it.  The default
    // believes only a snapshot whose samples are all of the current position.
    std::uint64_t most_health_staleness = 0;
    // The longest time that a state that admits work stands with no fact that proves it,
    // and the longest time between two probes in a row.  The default is one minute, sixty
    // periods of the heartbeat of a HealthPolicy.
    PositiveNanoseconds most_silence_ns =
        ::fixy::mint_refined_constant<::fixy::positive, std::uint64_t{60000000000ull}>();
};

struct QuarantineSnapshot {
    cog::Uuid cog_uuid{};
    QuarantineState state = QuarantineState::Unknown;
    ::fixy::Option<topology::HealthScore> health_score{};
    ::fixy::Bits<QuarantineSignal> signals{};
    std::uint16_t consecutive_recovery_probes = 0;
    std::uint32_t admitted_load_ppm = 0;
    std::uint64_t quarantine_since_ns = 0;
    std::uint64_t sequence = 0;
};

struct QuarantineEvent {
    cog::Uuid cog_uuid{};
    QuarantineState from = QuarantineState::Unknown;
    QuarantineState to = QuarantineState::Unknown;
    ::fixy::Option<topology::HealthScore> health_score{};
    ::fixy::Bits<QuarantineSignal> signals{};
    std::uint16_t consecutive_recovery_probes = 0;
    std::uint32_t admitted_load_ppm = 0;
    std::uint64_t sequence = 0;
};

// Building a policy belongs to process startup.
template <class Ctx>
concept CtxFitsQuarantineMint = ::foundation::effects::IsCtx<Ctx>
                             && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Init>;

// A health, failure or probe fact changes the state from a background
// thread.  The hot foreground records nothing.
template <class Ctx>
concept CtxFitsQuarantineRecord = ::foundation::effects::IsCtx<Ctx>
                               && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Bg>;

// An operator forces a state from startup or from a test.
template <class Ctx>
concept CtxFitsQuarantineOverride = ::foundation::effects::IsCtx<Ctx>
                                 && ::foundation::effects::CtxOwnsAnyOf<Ctx, ::foundation::effects::Effect::Init,
                                                                        ::foundation::effects::Effect::Test>;

namespace detail {

[[nodiscard]] constexpr bool same_uuid(cog::Uuid lhs, cog::Uuid rhs) noexcept {
    return lhs.hi == rhs.hi && lhs.lo == rhs.lo;
}

[[nodiscard]] constexpr std::uint32_t load_for(QuarantineState state, QuarantineConfig const& config) noexcept {
    switch (state) {
        case QuarantineState::Unknown:
            return 0;
        case QuarantineState::Healthy:
            return 1000000;
        case QuarantineState::Suspect:
            return 300000;
        case QuarantineState::Quarantined:
            return 0;
        case QuarantineState::Recovered:
            return config.canary_load_ppm;
        case QuarantineState::Permanent:
            return 0;
        default:
            return 0;
    }
}

[[nodiscard]] constexpr bool critical_health(topology::HealthSnapshot const& snapshot) noexcept {
    return snapshot.issues.test(topology::HealthIssue::UncorrectedEcc)
        || snapshot.issues.test(topology::HealthIssue::ThermalCritical)
        || snapshot.issues.test(topology::HealthIssue::WearCritical);
}

}  // namespace detail

// A policy holds at least one Cog slot, and at least one audit-event slot.
// A policy with no Cog slot holds no state, and a policy with no event slot
// loses each transition that it makes.
template <std::size_t MaxCogs, std::size_t MaxEvents>
concept QuarantineCapacity = (MaxCogs > 0) && (MaxEvents > 0);

template <std::size_t MaxCogs, std::size_t MaxEvents = MaxCogs * 4>
    requires QuarantineCapacity<MaxCogs, MaxEvents>
class QuarantinePolicy;

// The one door: the constructor of the policy is private, and this mint
// is its one friend.
template <std::size_t MaxCogs, std::size_t MaxEvents = MaxCogs * 4, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsQuarantineMint<Ctx>
[[nodiscard]] constexpr QuarantinePolicy<MaxCogs, MaxEvents>
mint_quarantine_policy(Ctx const&, QuarantineConfig config = {}) noexcept;

template <std::size_t MaxCogs, std::size_t MaxEvents>
    requires QuarantineCapacity<MaxCogs, MaxEvents>
class QuarantinePolicy : public ::foundation::Pinned<QuarantinePolicy<MaxCogs, MaxEvents>> {
    struct Slot {
        bool occupied = false;
        cog::Uuid cog_uuid{};
        QuarantineState state = QuarantineState::Unknown;
        ::fixy::Option<topology::HealthScore> health_score{};
        ::fixy::Bits<QuarantineSignal> signals{};
        std::uint16_t consecutive_recovery_probes = 0;
        std::uint64_t quarantine_since_ns = 0;
        // The time of the last snapshot that proved the state, or of the operator.  A state
        // that admits no work has none, so no proof from before it counts after it.
        ::fixy::Option<std::uint64_t> proved_ns{};
        // The time of the last passed probe of consecutive_recovery_probes.
        std::uint64_t answered_ns = 0;
        ::fixy::Monotonic<std::uint64_t> sequence = ::fixy::mint_monotonic<std::uint64_t>(0);
    };

    using SlotIndex = ::fixy::Index<MaxCogs>;
    using EventIndex = ::fixy::Index<MaxEvents>;

    ::fixy::FixedArray<Slot, MaxCogs> slots_{};
    ::fixy::FixedArray<QuarantineEvent, MaxEvents> events_{};
    // The slot that the next event overwrites.
    EventIndex next_event_ = ::fixy::index<0>();
    std::size_t event_count_ = 0;
    QuarantineConfig config_{};

    explicit constexpr QuarantinePolicy(QuarantineConfig config) noexcept : config_{config} {}

    template <std::size_t Cogs, std::size_t Events, ::foundation::effects::IsCtx Ctx>
        requires CtxFitsQuarantineMint<Ctx>
    friend constexpr QuarantinePolicy<Cogs, Events> mint_quarantine_policy(Ctx const&, QuarantineConfig) noexcept;

    // The slot of the Cog, or a free slot that this call gives to it.  A Cog
    // with no identifier, and a Cog that finds a full table, get no slot.
    // Complexity: O(MaxCogs).
    [[nodiscard]] constexpr ::fixy::Option<SlotIndex> find_or_insert(cog::CogIdentity const& id) noexcept {
        if (id.uuid.is_zero()) {
            return ::fixy::none;
        }
        for (SlotIndex const index : slots_.indices()) {
            Slot const& slot = slots_.at(index);
            if (slot.occupied && detail::same_uuid(slot.cog_uuid, id.uuid)) {
                return ::fixy::some(index);
            }
        }
        for (SlotIndex const index : slots_.indices()) {
            if (!slots_.at(index).occupied) {
                cog::Uuid const cog_uuid = id.uuid;
                slots_.update(index, [cog_uuid](Slot& slot) noexcept {
                    slot.occupied = true;
                    slot.cog_uuid = cog_uuid;
                });
                return ::fixy::some(index);
            }
        }
        return ::fixy::none;
    }

    // Complexity: O(MaxCogs).
    [[nodiscard]] constexpr ::fixy::Option<SlotIndex> find(cog::CogIdentity const& id) const noexcept {
        for (SlotIndex const index : slots_.indices()) {
            Slot const& slot = slots_.at(index);
            if (slot.occupied && detail::same_uuid(slot.cog_uuid, id.uuid)) {
                return ::fixy::some(index);
            }
        }
        return ::fixy::none;
    }

    // The slot of the Cog, when the fact carries a sequence after the last
    // sequence of the slot.  The slot then keeps the new sequence.  A fact
    // with an older sequence gets no slot.
    [[nodiscard]] constexpr ::fixy::Option<SlotIndex> admit_fact(cog::CogIdentity const& id,
                                                                 std::uint64_t sequence) noexcept {
        return find_or_insert(id).match(
            [this, sequence](SlotIndex index) noexcept -> ::fixy::Option<SlotIndex> {
                bool const is_advanced = slots_.update(
                    index, [sequence](Slot& slot) noexcept { return slot.sequence.try_advance(sequence); });
                if (!is_advanced) {
                    return ::fixy::none;
                }
                return ::fixy::some(index);
            },
            []() noexcept -> ::fixy::Option<SlotIndex> { return ::fixy::none; });
    }

    [[nodiscard]] constexpr QuarantineSnapshot snapshot(Slot const& slot) const noexcept {
        return QuarantineSnapshot{
            .cog_uuid = slot.cog_uuid,
            .state = slot.state,
            .health_score = slot.health_score,
            .signals = slot.signals,
            .consecutive_recovery_probes = slot.consecutive_recovery_probes,
            .admitted_load_ppm = detail::load_for(slot.state, config_),
            .quarantine_since_ns = slot.quarantine_since_ns,
            .sequence = slot.sequence.get(),
        };
    }

    constexpr void append_event(Slot const& slot, QuarantineState from, QuarantineState to) noexcept {
        QuarantineEvent const event{
            .cog_uuid = slot.cog_uuid,
            .from = from,
            .to = to,
            .health_score = slot.health_score,
            .signals = slot.signals,
            .consecutive_recovery_probes = slot.consecutive_recovery_probes,
            .admitted_load_ppm = detail::load_for(to, config_),
            .sequence = slot.sequence.get(),
        };
        events_.set(next_event_, event);
        next_event_ = next_event_.next_cyclic();
        if (event_count_ < MaxEvents) {
            ++event_count_;
        }
    }

    constexpr void transition_to(SlotIndex index, QuarantineState next, std::uint64_t now_ns) noexcept {
        QuarantineState const prior = slots_.at(index).state;
        if (prior == next) {
            return;
        }
        slots_.update(index, [next, now_ns](Slot& slot) noexcept {
            slot.state = next;
            if (next == QuarantineState::Quarantined && slot.quarantine_since_ns == 0) {
                slot.quarantine_since_ns = now_ns;
            }
            if (next == QuarantineState::Healthy || next == QuarantineState::Suspect
                || next == QuarantineState::Unknown) {
                slot.quarantine_since_ns = 0;
            }
            // The way out of these two needs new probes, and none from before them.
            if (next == QuarantineState::Quarantined || next == QuarantineState::Unknown) {
                slot.consecutive_recovery_probes = 0;
                slot.proved_ns = ::fixy::Option<std::uint64_t>{};
            }
        });
        append_event(slots_.at(index), prior, next);
    }

    // True when then_ns and now_ns are at most most_silence_ns apart, in either order.
    [[nodiscard]] constexpr bool is_near(std::uint64_t then_ns, std::uint64_t now_ns) const noexcept {
        std::uint64_t const distance = now_ns >= then_ns ? now_ns - then_ns : then_ns - now_ns;
        return distance <= config_.most_silence_ns.value();
    }

    // True when the Cog of slot passed recovery_probe_count probes in a row, the last one
    // near now_ns.
    [[nodiscard]] constexpr bool answers(Slot const& slot, std::uint64_t now_ns) const noexcept {
        return slot.consecutive_recovery_probes >= config_.recovery_probe_count.value()
            && is_near(slot.answered_ns, now_ns);
    }

    // The state of slot that is still proved at now_ns.  The states that admit no work need
    // no proof.
    [[nodiscard]] constexpr QuarantineState state_at(Slot const& slot, std::uint64_t now_ns) const noexcept {
        bool const is_proved = slot.proved_ns.match(
            [this, now_ns](std::uint64_t proved_ns) noexcept { return is_near(proved_ns, now_ns); },
            []() noexcept { return false; });
        if (detail::load_for(slot.state, config_) == 0 || is_proved) return slot.state;
        return answers(slot, now_ns) ? QuarantineState::Recovered : QuarantineState::Unknown;
    }

    // What a silent Cog keeps: no score, and the signal that no data came.
    static constexpr void forget_health(Slot& slot) noexcept {
        slot.health_score = ::fixy::Option<topology::HealthScore>{};
        slot.signals = {};
        slot.signals.set(QuarantineSignal::NoHealthData);
    }

    // Moves the Cog at index to the state that is still proved at now_ns.  Gives true for a
    // move.  Each fact does this first, so the event of the silence comes before the one of
    // the fact.
    constexpr bool retire_when_silent(SlotIndex index, std::uint64_t now_ns) noexcept {
        QuarantineState const proved = state_at(slots_.at(index), now_ns);
        if (proved == slots_.at(index).state) return false;
        slots_.update(index, [](Slot& slot) noexcept { forget_health(slot); });
        transition_to(index, proved, now_ns);
        return true;
    }

    // Notes that a fact proved the state of the Cog at index at now_ns.  A state that admits
    // no work takes no proof.  The last fact sets the time, also after a clock that went
    // back, so the bound starts anew there.
    constexpr void prove(SlotIndex index, std::uint64_t now_ns) noexcept {
        if (detail::load_for(slots_.at(index).state, config_) == 0) return;
        slots_.update(index, [now_ns](Slot& slot) noexcept { slot.proved_ns = ::fixy::some(now_ns); });
    }

    // True for a snapshot that proves the state that it gives: it has a score, so each source
    // of the Cog gave evidence, and its oldest sample is young enough.
    [[nodiscard]] constexpr bool is_proof(::fixy::Stale<topology::HealthSnapshot> const& graded) const noexcept {
        return graded.peek().score.is_some() && !graded.is_infinite()
            && graded.staleness().value <= config_.most_health_staleness;
    }

    // The state after a suspicion: a bad fact that proves no state.  It never gives load.
    [[nodiscard]] static constexpr QuarantineState after_suspicion(QuarantineState state) noexcept {
        return state == QuarantineState::Healthy ? QuarantineState::Suspect : state;
    }

    // The next state of slot.  The bad facts of the snapshot come first, and they count
    // at each age.
    [[nodiscard]] constexpr QuarantineState state_from_health(Slot const& slot,
                                                              ::fixy::Stale<topology::HealthSnapshot> const& graded,
                                                              ::fixy::Bits<QuarantineSignal>& signals) const noexcept {
        topology::HealthSnapshot const health = graded.peek();
        if (slot.state == QuarantineState::Permanent) {
            return QuarantineState::Permanent;
        }
        if (detail::critical_health(health)) {
            signals.set(QuarantineSignal::CriticalHealthIssue);
            return QuarantineState::Quarantined;
        }
        auto const is_at_or_below = [&health](topology::HealthScore limit) noexcept {
            return health.score.match(
                [limit](topology::HealthScore score) noexcept { return score.raw() <= limit.raw(); },
                []() noexcept { return false; });
        };
        if (health.state == topology::HealthState::Quarantined || is_at_or_below(config_.quarantine_at_or_below)) {
            signals.set(QuarantineSignal::HealthQuarantine);
            return QuarantineState::Quarantined;
        }
        if (health.state == topology::HealthState::Suspect || is_at_or_below(config_.suspect_at_or_below)) {
            signals.set(QuarantineSignal::HealthSuspect);
            // A Quarantined Cog leaves only through its probes or the operator.
            bool const can_prove = is_proof(graded) && slot.state != QuarantineState::Quarantined;
            return can_prove ? QuarantineState::Suspect : after_suspicion(slot.state);
        }
        if (health.state == topology::HealthState::Unknown || !is_proof(graded)) {
            signals.set(QuarantineSignal::NoHealthData);
            return slot.state;
        }
        if (slot.state == QuarantineState::Recovered) {
            return QuarantineState::Healthy;
        }
        if (slot.state == QuarantineState::Quarantined) {
            return QuarantineState::Quarantined;
        }
        return QuarantineState::Healthy;
    }

public:
    [[nodiscard]] constexpr QuarantineConfig config() const noexcept { return config_; }

    // Takes the snapshot of a scorer with its grade.  A bad snapshot counts at each
    // grade, and a good one only as a proof (is_proof).
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsQuarantineRecord<Ctx>
    [[nodiscard]] constexpr bool on_health_event(Ctx const&, cog::CogIdentity const& cog,
                                                 ::fixy::Stale<topology::HealthSnapshot> const& graded,
                                                 std::uint64_t now_ns) noexcept {
        return admit_fact(cog, graded.peek().sequence)
            .match(
                [this, &graded, now_ns](SlotIndex index) noexcept {
                    static_cast<void>(retire_when_silent(index, now_ns));
                    // The body reads this object through a const name, so it
                    // reaches no writer of the slots that it updates.
                    auto const& self = *this;
                    QuarantineState const next = slots_.update(index, [&self, &graded](Slot& slot) noexcept {
                        slot.signals = {};
                        QuarantineState const decided = self.state_from_health(slot, graded, slot.signals);
                        bool const has_data = !slot.signals.test(QuarantineSignal::NoHealthData);
                        slot.health_score = has_data ? graded.peek().score : ::fixy::Option<topology::HealthScore>{};
                        return decided;
                    });
                    bool const has_data = !slots_.at(index).signals.test(QuarantineSignal::NoHealthData);
                    transition_to(index, next, now_ns);
                    if (has_data && is_proof(graded)) prove(index, now_ns);
                    return true;
                },
                []() noexcept { return false; });
    }

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsQuarantineRecord<Ctx>
    [[nodiscard]] constexpr bool on_asymmetric_failure(Ctx const&, cog::CogIdentity const& cog,
                                                       topology::FailureClass cls, std::uint64_t now_ns,
                                                       std::uint64_t sequence) noexcept {
        return admit_fact(cog, sequence)
            .match(
                [this, cls, now_ns](SlotIndex index) noexcept {
                    static_cast<void>(retire_when_silent(index, now_ns));
                    QuarantineState const next = slots_.update(index, [cls](Slot& slot) noexcept {
                        slot.signals = {};
                        QuarantineState decided = slot.state;
                        if (cls == topology::FailureClass::BidiFailed) {
                            slot.signals.set(QuarantineSignal::AsymmetricDead);
                            // Only the operator takes a Cog out of Permanent.
                            if (slot.state != QuarantineState::Permanent) decided = QuarantineState::Quarantined;
                        } else if (cls == topology::FailureClass::TxBroken || cls == topology::FailureClass::RxBroken) {
                            slot.signals.set(QuarantineSignal::AsymmetricSuspect);
                            decided = after_suspicion(slot.state);
                        }
                        return decided;
                    });
                    transition_to(index, next, now_ns);
                    return true;
                },
                []() noexcept { return false; });
    }

    // Takes the outcome of one probe of the Cog, in each state.  recovery_probe_count passed
    // probes in a row prove the canary load.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsQuarantineRecord<Ctx>
    [[nodiscard]] constexpr bool record_recovery_probe(Ctx const&, cog::CogIdentity const& cog,
                                                       observe::ProbeOutcome outcome, std::uint64_t now_ns) noexcept {
        return admit_fact(cog, outcome.sequence)
            .match(
                [this, &outcome, now_ns](SlotIndex index) noexcept {
                    static_cast<void>(retire_when_silent(index, now_ns));
                    auto const& self = *this;
                    slots_.update(index, [&self, &outcome, now_ns](Slot& slot) noexcept {
                        slot.signals = {};
                        slot.signals.set(outcome.ok() ? QuarantineSignal::RecoveryProbePassed
                                                      : QuarantineSignal::RecoveryProbeFailed);
                        // A probe after a long pause is the first one of a row.
                        if (!outcome.ok() || !self.is_near(slot.answered_ns, now_ns))
                            slot.consecutive_recovery_probes = 0;
                        if (!outcome.ok()) return;
                        slot.answered_ns = now_ns;
                        if (slot.consecutive_recovery_probes < self.config_.recovery_probe_count.value()) {
                            ++slot.consecutive_recovery_probes;
                        }
                    });
                    // A Recovered Cog has no proof but its probes, so a failed one ends it.
                    static_cast<void>(retire_when_silent(index, now_ns));
                    QuarantineState const state = slots_.at(index).state;
                    bool const waits_for_probes =
                        state == QuarantineState::Quarantined || state == QuarantineState::Unknown;
                    if (waits_for_probes && answers(slots_.at(index), now_ns)) {
                        slots_.update(index, [](Slot& slot) noexcept {
                            slot.signals.set(QuarantineSignal::RecoveryThresholdMet);
                        });
                        transition_to(index, QuarantineState::Recovered, now_ns);
                    }
                    return true;
                },
                []() noexcept { return false; });
    }

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsQuarantineRecord<Ctx>
    [[nodiscard]] constexpr bool check_permanent_deadline(Ctx const&, cog::CogIdentity const& cog, std::uint64_t now_ns,
                                                          std::uint64_t sequence) noexcept {
        return admit_fact(cog, sequence)
            .match(
                [this, now_ns](SlotIndex index) noexcept {
                    slots_.update(index, [](Slot& slot) noexcept { slot.signals = {}; });
                    Slot const& slot = slots_.at(index);
                    if (slot.state != QuarantineState::Quarantined || slot.quarantine_since_ns == 0
                        || now_ns < slot.quarantine_since_ns
                        || now_ns - slot.quarantine_since_ns < config_.permanent_after_ns.value()) {
                        return true;
                    }
                    slots_.update(index, [](Slot& held) noexcept {
                        held.signals.set(QuarantineSignal::PermanentTimerElapsed);
                        held.signals.set(QuarantineSignal::PermanentRequiresOperator);
                    });
                    append_event(slot, slot.state, slot.state);
                    return true;
                },
                []() noexcept { return false; });
    }

    // The authority goes back to the caller with its own brand, so a
    // caller holds one token across many overrides.
    template <::foundation::effects::IsCtx Ctx, class Brand>
        requires CtxFitsQuarantineOverride<Ctx>
    [[nodiscard]] constexpr ::foundation::permissions::Permission<quarantine_tag::OperatorOverride, Brand>
    operator_override(Ctx const&,
                      ::foundation::permissions::Permission<quarantine_tag::OperatorOverride, Brand>&& authority,
                      cog::CogIdentity const& cog, QuarantineState forced, std::uint64_t now_ns,
                      std::uint64_t sequence) noexcept {
        admit_fact(cog, sequence)
            .match(
                [this, forced, now_ns](SlotIndex index) noexcept {
                    slots_.update(index, [](Slot& slot) noexcept {
                        slot.signals = {};
                        slot.signals.set(QuarantineSignal::OperatorOverride);
                    });
                    transition_to(index, forced, now_ns);
                    prove(index, now_ns);
                },
                []() noexcept {});
        return std::move(authority);
    }

    // Moves each silent Cog to the state that is still proved, which is Recovered for a Cog
    // that answers and Unknown for another, and gives the count of them.  A read needs no such
    // call, because it sees the silence itself.  The call puts the event of the silence in
    // the ring, for a caller that acts on events.  Complexity: linear in the Cogs.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsQuarantineRecord<Ctx>
    [[nodiscard]] constexpr std::size_t retire_silent_cogs(Ctx const&, std::uint64_t now_ns) noexcept {
        std::size_t retired = 0;
        for (SlotIndex const index : slots_.indices()) {
            if (retire_when_silent(index, now_ns)) ++retired;
        }
        return retired;
    }

    // The state of the Cog at now_ns.  A silent Cog is Recovered when it answers its probes,
    // and Unknown when it does not.
    [[nodiscard]] constexpr QuarantineState state(cog::CogIdentity const& id, std::uint64_t now_ns) const noexcept {
        return current(id, now_ns).state;
    }

    // The snapshot of the Cog at now_ns, with the load that it can get then.
    [[nodiscard]] constexpr QuarantineSnapshot current(cog::CogIdentity const& id,
                                                       std::uint64_t now_ns) const noexcept {
        return find(id).match(
            [this, now_ns](SlotIndex index) noexcept {
                Slot slot = slots_.at(index);
                QuarantineState const proved = state_at(slot, now_ns);
                if (proved != slot.state) {
                    forget_health(slot);
                    slot.state = proved;
                }
                return snapshot(slot);
            },
            [&id]() noexcept {
                QuarantineSnapshot missing{};
                missing.cog_uuid = id.uuid;
                return missing;
            });
    }

    [[nodiscard]] constexpr std::size_t transition_event_count() const noexcept { return event_count_; }

    // The event at index, counted from the oldest event that the ring
    // keeps, or no value at or past the count.
    [[nodiscard]] constexpr ::fixy::Option<QuarantineEvent> transition_event_at(std::size_t index) const noexcept {
        if (index >= event_count_) {
            return ::fixy::none;
        }
        // index counts from the oldest surviving event, which is not
        // slot zero once the ring has wrapped. Before the wrap the
        // write cursor equals the count, so the subtraction is zero
        // modulo the size and the base is slot zero. After the wrap
        // the write cursor is itself the oldest surviving slot.
        const std::size_t base = (next_event_.raw() + MaxEvents - event_count_) % MaxEvents;
        return EventIndex::check((base + index) % MaxEvents).map([this](EventIndex slot) noexcept {
            return events_.at(slot);
        });
    }
};

template <std::size_t MaxCogs, std::size_t MaxEvents, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsQuarantineMint<Ctx>
[[nodiscard]] constexpr QuarantinePolicy<MaxCogs, MaxEvents> mint_quarantine_policy(Ctx const&,
                                                                                    QuarantineConfig config) noexcept {
    return QuarantinePolicy<MaxCogs, MaxEvents>{config};
}

}  // namespace crucible::warden
