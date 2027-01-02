// The compile-time checks of crucible/warden/Quarantine.h.

#include <crucible/warden/Quarantine.h>

namespace crucible::warden {

static_assert(::foundation::diag::is_diagnostic_class_v<QuarantineTransition>);
static_assert(std::is_trivially_copyable_v<QuarantineSnapshot>);
static_assert(std::is_trivially_copyable_v<QuarantineEvent>);
static_assert(sizeof(QuarantineEvent) <= 64);
static_assert(!std::is_default_constructible_v<QuarantinePolicy<2>>);
static_assert(!std::is_constructible_v<QuarantinePolicy<2>, QuarantineConfig>,
              "The constructor is private.  A policy comes only from mint_quarantine_policy.");
static_assert(CtxFitsQuarantineMint<::fixy::ColdInitCtx>);
static_assert(!CtxFitsQuarantineMint<::fixy::BgDrainCtx>);
static_assert(CtxFitsQuarantineRecord<::fixy::BgDrainCtx>);
static_assert(!CtxFitsQuarantineRecord<::fixy::HotFgCtx>);
static_assert(!CtxFitsQuarantineRecord<::fixy::ColdInitCtx>);
static_assert(CtxFitsQuarantineOverride<::fixy::ColdInitCtx>);
static_assert(CtxFitsQuarantineOverride<::fixy::TestRunnerCtx>);
static_assert(!CtxFitsQuarantineOverride<::fixy::BgDrainCtx>);
// Only a context that owns Init mints the operator authority.  A test
// runner can use a token in an override, but it cannot make one.
static_assert(!::foundation::permissions::permission_row_empty(^^quarantine_tag::OperatorOverride));
static_assert(::foundation::permissions::PermissionRootArgs<quarantine_tag::OperatorOverride, ::fixy::ColdInitCtx>);
static_assert(!::foundation::permissions::PermissionRootArgs<quarantine_tag::OperatorOverride, ::fixy::BgDrainCtx>);
static_assert(!::foundation::permissions::PermissionRootArgs<quarantine_tag::OperatorOverride, ::fixy::HotFgCtx>);
static_assert(!::foundation::permissions::PermissionRootArgs<quarantine_tag::OperatorOverride, ::fixy::TestRunnerCtx>);

// The load table.  Each row gives one kind of news, and the state that each state goes to
// after it, in the order Unknown, Healthy, Suspect, Quarantined, Recovered, Permanent.
namespace detail::load_check {

using State = QuarantineState;
using Row = ::fixy::FixedArray<State, 6>;

[[nodiscard]] constexpr ::fixy::BgDrainCtx grant_background() noexcept {
    return ::fixy::BgDrainCtx{::foundation::effects::testing::bg()};
}
[[nodiscard]] constexpr ::fixy::ColdInitCtx grant_init() noexcept {
    return ::fixy::ColdInitCtx{::foundation::effects::testing::init()};
}

// The time of the facts that build the first state, and of the news a little later.
constexpr std::uint64_t kStart = 1000;
constexpr std::uint64_t kNews = 2000;

constexpr Row kStates{State::Unknown,     State::Healthy,   State::Suspect,
                      State::Quarantined, State::Recovered, State::Permanent};

enum class News : std::uint8_t {
    // No fact, a little later and after the bound of the silence.
    none,
    silence,
    // Facts that prove no state.
    snapshot_without_data,
    old_good_snapshot,
    old_suspect_snapshot,
    suspect_snapshot_without_score,
    one_way_failure,
    failed_probe,
    one_passed_probe,
    // Facts that prove that the Cog must not work.
    old_quarantined_snapshot,
    quarantined_snapshot,
    critical_fault,
    dead_link,
    // The three proofs of a load.
    suspect_snapshot,
    good_snapshot,
    passed_probes,
};

// Each kind of news.
consteval auto each_news() {
    ::fixy::FixedArray<News, 16> all{};
    for (::fixy::Index<16> const place : all.indices())
        all.set(
            place,
            ::fixy::enum_from<News>(::fixy::wrapping_narrow<std::uint8_t>(place.raw())).expect("each place is a kind"));
    return all;
}

// The load of a state in the default configuration.
consteval std::uint32_t load_of(State state) { return warden::detail::load_for(state, QuarantineConfig{}); }

// The load that news proves, or 0 for news that is no proof of a load.
consteval std::uint32_t proved_load(News news) {
    if (news == News::suspect_snapshot) return load_of(State::Suspect);
    if (news == News::good_snapshot) return load_of(State::Healthy);
    return news == News::passed_probes ? load_of(State::Recovered) : 0;
}

// One Cog with its policy, which needs two passed probes in a row.
class OneCog {
    cog::CogIdentity cog_{};
    QuarantinePolicy<1> policy_;
    std::uint64_t sequence_ = 0;

    consteval bool see(topology::HealthState state, ::fixy::Option<topology::HealthScore> score, bool is_old,
                       std::uint64_t now_ns, bool is_critical = false) {
        topology::HealthSnapshot snapshot{
            .cog_uuid = cog_.uuid, .state = state, .score = score, .sequence = ++sequence_};
        if (is_critical) snapshot.issues.set(topology::HealthIssue::ThermalCritical);
        ::fixy::SequenceSource sequences = ::fixy::mint_sequence_source(grant_init());
        ::fixy::SequenceStamp const sampled = sequences.stamp();
        if (is_old) static_cast<void>(sequences.advance());
        return policy_.on_health_event(grant_background(), cog_,
                                       ::fixy::Stale<topology::HealthSnapshot>::at(snapshot, sequences, sampled),
                                       now_ns);
    }

    consteval bool probe(bool has_passed, std::uint64_t now_ns) {
        observe::ProbeOutcome outcome{};
        outcome.failure =
            has_passed ? observe::SyntheticProbeFailureClass::None : observe::SyntheticProbeFailureClass::Timeout;
        outcome.sequence = ++sequence_;
        return policy_.record_recovery_probe(grant_background(), cog_, outcome, now_ns);
    }

    consteval bool find_failure(topology::FailureClass failure, std::uint64_t now_ns) {
        return policy_.on_asymmetric_failure(grant_background(), cog_, failure, now_ns, ++sequence_);
    }

    static consteval QuarantineConfig config() {
        QuarantineConfig config{};
        config.recovery_probe_count = ::fixy::mint_refined_constant<::fixy::positive, std::uint16_t{2}>();
        return config;
    }

public:
    // A Cog in the state start, which each time gets there through the facts that lead to it.
    explicit consteval OneCog(State start) : policy_{mint_quarantine_policy<1>(grant_init(), config())} {
        cog_.uuid = cog::Uuid{1, 2};
        bool is_taken = give(News::snapshot_without_data, kStart);
        if (start == State::Healthy) is_taken = give(News::good_snapshot, kStart) && is_taken;
        if (start == State::Suspect) is_taken = give(News::suspect_snapshot, kStart) && is_taken;
        if (start == State::Quarantined) is_taken = give(News::quarantined_snapshot, kStart) && is_taken;
        if (start == State::Recovered) is_taken = give(News::passed_probes, kStart) && is_taken;
        if (start == State::Permanent) {
            auto authority =
                ::foundation::permissions::mint_permission_root<quarantine_tag::OperatorOverride>(grant_init());
            authority = policy_.operator_override(grant_init(), std::move(authority), cog_, start, kStart, ++sequence_);
            ::foundation::linear::drop(std::move(authority));
        }
        if (!is_taken || state(kStart) != start) ::fixy::fatal("the facts lead to another state");
    }

    [[nodiscard]] consteval State state(std::uint64_t now_ns) const { return policy_.state(cog_, now_ns); }

    // Gives news to the policy at now_ns.  False when it refuses the fact.
    consteval bool give(News news, std::uint64_t now_ns) {
        auto const score = [](std::uint16_t value) { return ::fixy::some(topology::HealthScore{value}); };
        ::fixy::Option<topology::HealthScore> const no_score{};
        switch (news) {
            case News::none:
            case News::silence:
                return true;
            case News::snapshot_without_data:
                return see(topology::HealthState::Unknown, no_score, false, now_ns);
            case News::old_good_snapshot:
                return see(topology::HealthState::Healthy, score(1000), true, now_ns);
            case News::old_suspect_snapshot:
                return see(topology::HealthState::Suspect, score(700), true, now_ns);
            case News::suspect_snapshot_without_score:
                return see(topology::HealthState::Suspect, no_score, false, now_ns);
            case News::one_way_failure:
                return find_failure(topology::FailureClass::TxBroken, now_ns)
                    && find_failure(topology::FailureClass::RxBroken, now_ns);
            case News::failed_probe:
                return probe(false, now_ns);
            case News::one_passed_probe:
                return probe(true, now_ns);
            case News::old_quarantined_snapshot:
                return see(topology::HealthState::Quarantined, score(100), true, now_ns);
            case News::quarantined_snapshot:
                return see(topology::HealthState::Quarantined, score(100), false, now_ns);
            case News::critical_fault:
                return see(topology::HealthState::Permanent, no_score, false, now_ns, true);
            case News::dead_link:
                return find_failure(topology::FailureClass::BidiFailed, now_ns);
            case News::suspect_snapshot:
                return see(topology::HealthState::Suspect, score(700), false, now_ns);
            case News::good_snapshot:
                return see(topology::HealthState::Healthy, score(1000), false, now_ns);
            case News::passed_probes:
                return probe(true, now_ns) && probe(true, now_ns);
            default:
                return false;
        }
    }
};

// The state of a Cog in the state start after news.
consteval State state_after(State start, News news) {
    OneCog cog{start};
    if (!cog.give(news, kNews)) ::fixy::fatal("the policy refused a fact");
    return cog.state(news == News::silence ? kNews + QuarantineConfig{}.most_silence_ns.value() : kNews);
}

consteval Row states_after(News news) {
    Row after{};
    for (::fixy::Index<6> const place : kStates.indices())
        after.set(place, state_after(kStates.at(place), news));
    return after;
}

constexpr State U = State::Unknown;
constexpr State H = State::Healthy;
constexpr State S = State::Suspect;
constexpr State Q = State::Quarantined;
constexpr State R = State::Recovered;
constexpr State P = State::Permanent;

static_assert(states_after(News::none) == Row{U, H, S, Q, R, P});
static_assert(states_after(News::silence) == Row{U, U, U, Q, U, P});
static_assert(states_after(News::snapshot_without_data) == Row{U, H, S, Q, R, P});
static_assert(states_after(News::old_good_snapshot) == Row{U, H, S, Q, R, P});
static_assert(states_after(News::old_suspect_snapshot) == Row{U, S, S, Q, R, P});
static_assert(states_after(News::suspect_snapshot_without_score) == Row{U, S, S, Q, R, P});
static_assert(states_after(News::one_way_failure) == Row{U, S, S, Q, R, P});
static_assert(states_after(News::failed_probe) == Row{U, H, S, Q, U, P});
static_assert(states_after(News::one_passed_probe) == Row{U, H, S, Q, R, P});
static_assert(states_after(News::old_quarantined_snapshot) == Row{Q, Q, Q, Q, Q, P});
static_assert(states_after(News::quarantined_snapshot) == Row{Q, Q, Q, Q, Q, P});
static_assert(states_after(News::critical_fault) == Row{Q, Q, Q, Q, Q, P});
static_assert(states_after(News::dead_link) == Row{Q, Q, Q, Q, Q, P});
static_assert(states_after(News::suspect_snapshot) == Row{S, S, S, Q, S, P});
static_assert(states_after(News::good_snapshot) == Row{H, H, H, Q, H, P});
static_assert(states_after(News::passed_probes) == Row{R, H, S, R, R, P});

// The rule of the table: a load rises only to the load that a proof names.  Thus no news
// and no worse news ever raises one.
consteval bool only_a_proof_raises_a_load() {
    for (News const news : each_news())
        for (State const start : kStates)
            if (load_of(state_after(start, news)) > ::fixy::max(load_of(start), proved_load(news))) return false;
    return true;
}
static_assert(only_a_proof_raises_a_load());

// The second rule: an isolated Cog leaves only through its own door.  For Quarantined, that
// is a row of passed probes, and no health snapshot of any kind.  For Permanent, it is the
// operator, and no news.
consteval bool isolation_ends_only_at_its_door() {
    for (News const news : each_news()) {
        if (news != News::passed_probes && state_after(State::Quarantined, news) != State::Quarantined) return false;
        if (state_after(State::Permanent, news) != State::Permanent) return false;
    }
    return true;
}
static_assert(isolation_ends_only_at_its_door());

// No state but Permanent is a dead end: probes and then good health lead to the full load.
// They are the proofs that need no load of their own to come.
consteval bool each_state_has_a_way_back() {
    for (State const start : kStates) {
        OneCog cog{start};
        bool const is_taken = cog.give(News::passed_probes, kNews) && cog.give(News::good_snapshot, kNews);
        if (!is_taken || cog.state(kNews) != (start == State::Permanent ? State::Permanent : State::Healthy))
            return false;
    }
    return true;
}
static_assert(each_state_has_a_way_back());

}  // namespace detail::load_check

}  // namespace crucible::warden
