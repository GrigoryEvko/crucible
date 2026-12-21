#include <crucible/perf/Senses.h>
#include <crucible/perf/WorkloadProfiler.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <type_traits>
#include <utility>
#include "perf_capabilities.h"
#include <fixy/Core.h>
#include <fixy/check/Check.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using crucible::perf::ProfiledDecision;
using crucible::perf::WorkloadProfiler;
using crucible::perf::dispatch_workload_decision;
using fixy::concurrent::ParallelismDecision;
using fixy::concurrent::ParallelismRule;
using fixy::concurrent::WorkBudget;

// The tag of a read of the hub.  The test context holds Nondet.
constexpr ::foundation::effects::cap::Nondet kRead = ::foundation::effects::testing::test().nondet;

// Every profiler in this test comes from the mint, under a cold init
// context.
[[nodiscard]] WorkloadProfiler make_profiler() noexcept {
    return crucible::perf::mint_workload_profiler(::fixy::ColdInitCtx{::foundation::effects::testing::init()});
}

// The Senses of the mask.  The probe of each tracepoint reads beneath the
// sys root of a set of the host roots, which ends with the load.
[[nodiscard]] crucible::perf::Senses load_senses(crucible::perf::SensesMask which) noexcept {
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(startup, ::fixy::fs::RootPlan{});
    return crucible::perf::Senses::load_subset(startup, roots.ref(), which);
}

// A Senses that attaches no facade, as a host with no BPF capability gives.
[[nodiscard]] crucible::perf::Senses load_no_facade() noexcept { return load_senses(crucible::perf::SensesMask{}); }

// A state that holds a Senses and the profiler that reads it, as a keeper
// of the process holds them.
struct ProfiledState {
    crucible::perf::Senses senses;
    WorkloadProfiler profiler;
};

// The function builds the state from locals and gives it back by moves.
[[nodiscard]] ProfiledState build_state() noexcept {
    crucible::perf::Senses senses = load_senses(crucible::perf::SensesMask{.sense_hub = true});
    WorkloadProfiler profiler = make_profiler();
    return ProfiledState{.senses = std::move(senses), .profiler = std::move(profiler)};
}

// The header asserts that the proof of origin carries no storage.
// Restating it here is the per-translation-unit witness that it keeps
// that across this layer.
static_assert(sizeof(ProfiledDecision) == sizeof(ParallelismDecision),
              "ProfiledDecision must collapse to sizeof(ParallelismDecision)");

static_assert(!std::is_copy_constructible_v<WorkloadProfiler>,
              "a profiler holds the baseline of one hub, and a copy would give a second baseline");
static_assert(!std::is_copy_assignable_v<WorkloadProfiler>,
              "a profiler holds the baseline of one hub, and a copy would give a second baseline");
static_assert(std::is_move_constructible_v<WorkloadProfiler>, "moving a profiler into a Keeper state struct must work");
static_assert(std::is_move_assignable_v<WorkloadProfiler>, "see move-ctor rationale");

// These two constants arrive through the sense headers, and naming them
// here is what keeps the unused-constant warning quiet.
static_assert(crucible::perf::TIMELINE_MASK == 4095, "TIMELINE_MASK = TIMELINE_CAPACITY - 1; assumes power-of-two "
                                                     "capacity so slot = idx & mask is one bitwise AND");
static_assert(crucible::perf::PMU_SAMPLE_MASK == crucible::perf::PMU_SAMPLE_CAPACITY - 1,
              "PMU_SAMPLE_MASK = capacity - 1; assumes power-of-two");

}  // namespace

int main() {
    int failures = 0;
    int load_verdict = 0;

    {
        WorkloadProfiler profiler = make_profiler();
        crucible::perf::Senses const no_facade = load_no_facade();

        // This budget is L3-resident, so the structural rule recommends
        // parallel.  A Senses with no hub gives no telemetry, so the
        // profiler must forward that verbatim.
        const WorkBudget budget{
            .read_bytes = 8 * 1024 * 1024,
            .write_bytes = 8 * 1024 * 1024,
            .item_count = 1u << 20,
        };
        const auto bare = ParallelismRule::recommend(kRead, budget);
        for (int i = 0; i < 5; ++i) {
            const auto dec = profiler.recommend_bare(kRead, no_facade, budget);
            if (dec.kind != bare.kind || dec.factor != bare.factor) {
                ::fixy::report(::fixy::Sink::Err,
                               "the pass-through of a Senses with no hub diverged: kind={}/{} "
                               "factor={}/{} on iteration {}\n",
                               static_cast<int>(dec.kind), static_cast<int>(bare.kind), dec.factor, bare.factor, i);
                ++failures;
            }
            if (profiler.last_was_demoted()) {
                ::fixy::report(::fixy::Sink::Err, "a Senses with no hub must never give a demotion (i={})\n", i);
                ++failures;
            }
        }
    }

    // A state that holds a Senses and its profiler moves as one value.  The
    // profiler holds no Senses, so each call reads the Senses of the state
    // where it lives at that time, and no call reads a Senses that ended.
    {
        ProfiledState built = build_state();
        ProfiledState moved = std::move(built);
        const WorkBudget budget{
            .read_bytes = 8 * 1024 * 1024,
            .write_bytes = 8 * 1024 * 1024,
            .item_count = 1u << 20,
        };
        const auto bare = ParallelismRule::recommend(kRead, budget);
        const auto first = moved.profiler.recommend_bare(kRead, moved.senses, budget);
        if (first.kind != bare.kind || first.factor != bare.factor || moved.profiler.last_was_demoted()) {
            ::fixy::report(::fixy::Sink::Err, "the first call of a moved state must give the structural decision\n");
            ++failures;
        }
        const auto second = moved.profiler.recommend_bare(kRead, moved.senses, budget);
        if (second.factor > first.factor) {
            ::fixy::report(::fixy::Sink::Err, "a moved state must never grow the factor: first={} second={}\n",
                           first.factor, second.factor);
            ++failures;
        }
    }

    // The cache-tier gate fires first, so the profiler short-circuits
    // without reading any telemetry.  That must hold even with senses
    // attached.
    {
        auto senses = load_senses(crucible::perf::SensesMask{.sense_hub = true});
        WorkloadProfiler profiler = make_profiler();

        const WorkBudget tiny_budget{
            .read_bytes = 1024,  // ~L1d-resident on every modern CPU
            .write_bytes = 1024,
            .item_count = 256,
        };
        const auto dec = profiler.recommend_bare(kRead, senses, tiny_budget);
        if (dec.kind != ParallelismDecision::Kind::Sequential) {
            ::fixy::report(::fixy::Sink::Err, "L1-resident must be Sequential; got kind={} factor={}\n",
                           static_cast<int>(dec.kind), dec.factor);
            ++failures;
        }
        if (profiler.last_was_demoted()) {
            ::fixy::report(::fixy::Sink::Err, "L1-resident Sequential is structural, NOT a demotion\n");
            ++failures;
        }
        // A sequential decision skips telemetry, so the deltas stay at
        // zero.
        if (profiler.last_futex_wait_delta() != 0 || profiler.last_ctx_vol_delta() != 0) {
            ::fixy::report(::fixy::Sink::Err, "Sequential decisions should not record telemetry deltas\n");
            ++failures;
        }
    }

    // The first call captures a baseline and later calls produce real
    // deltas.  Only the shape of that is checked here.  Driving an actual
    // demotion would need injectable telemetry, which is more than a
    // smoke test is worth.
    {
        auto senses = load_senses(crucible::perf::SensesMask{.sense_hub = true});
        WorkloadProfiler profiler = make_profiler();

        const WorkBudget l3_budget{
            .read_bytes = 8 * 1024 * 1024,
            .write_bytes = 8 * 1024 * 1024,
            .item_count = 1u << 20,
        };

        // With no baseline yet, the first call can only return the
        // structural decision.
        const auto first = profiler.recommend_bare(kRead, senses, l3_budget);
        if (profiler.last_was_demoted()) {
            ::fixy::report(::fixy::Sink::Err, "first call cannot demote (no baseline) but did\n");
            ++failures;
        }

        // The second call has a baseline, so the deltas fill in when the
        // sense hub is attached.  Without the capability to attach it,
        // both stay at zero.
        const auto second = profiler.recommend_bare(kRead, senses, l3_budget);
        const bool senses_attached = senses.coverage().sense_hub_attached;
        // A process with the BPF capabilities must attach the hub.  A
        // process without them runs the checks of an unattached hub below,
        // and the test prints one skip line for the attached part.
        if (!senses_attached) {
            load_verdict = crucible::test::verdict_of_no_load("perf::WorkloadProfiler with an attached sense hub");
        }

        // The exact factor depends on the host topology, so it is not
        // asserted.  What is asserted is direction: the profiler may
        // demote, and may never raise the factor it was given.
        if (first.kind == ParallelismDecision::Kind::Parallel && second.kind == ParallelismDecision::Kind::Parallel
            && second.factor > first.factor) {
            ::fixy::report(::fixy::Sink::Err,
                           "WorkloadProfiler must never promote (or grow factor); "
                           "first={} second={}\n",
                           first.factor, second.factor);
            ++failures;
        }
        // An unattached hub can produce neither a delta nor a demotion.
        if (!senses_attached) {
            if (profiler.last_futex_wait_delta() != 0 || profiler.last_ctx_vol_delta() != 0) {
                ::fixy::report(::fixy::Sink::Err, "un-attached SenseHub must not produce non-zero deltas\n");
                ++failures;
            }
            if (profiler.last_was_demoted()) {
                ::fixy::report(::fixy::Sink::Err, "un-attached SenseHub must not produce demotion\n");
                ++failures;
            }
        }
    }

    {
        WorkloadProfiler profiler = make_profiler();
        if (profiler.last_was_demoted() || profiler.last_futex_wait_delta() != 0
            || profiler.last_ctx_vol_delta() != 0) {
            ::fixy::report(::fixy::Sink::Err, "fresh profiler diagnostics not at zero\n");
            ++failures;
        }
        const auto cfg = profiler.config();
        if (cfg.futex_wait_demote_threshold == 0 || cfg.ctx_vol_demote_threshold == 0) {
            ::fixy::report(::fixy::Sink::Err, "default thresholds should be non-zero\n");
            ++failures;
        }
    }

    {
        WorkloadProfiler profiler = make_profiler();
        crucible::perf::Senses const no_facade = load_no_facade();
        const WorkBudget budget{
            .read_bytes = 8 * 1024 * 1024,
            .write_bytes = 8 * 1024 * 1024,
            .item_count = 1u << 20,
        };
        (void)profiler.recommend_bare(kRead, no_facade, budget);
        (void)profiler.recommend_bare(kRead, no_facade, budget);
        profiler.reset();
        if (profiler.last_was_demoted() || profiler.last_futex_wait_delta() != 0
            || profiler.last_ctx_vol_delta() != 0) {
            ::fixy::report(::fixy::Sink::Err, "reset() must zero diagnostics\n");
            ++failures;
        }
    }

    {
        WorkloadProfiler profiler_src = make_profiler();
        WorkloadProfiler profiler_sink = std::move(profiler_src);
        crucible::perf::Senses const no_facade = load_no_facade();
        const WorkBudget budget{
            .read_bytes = 1024,
            .write_bytes = 1024,
            .item_count = 256,
        };
        const auto dec = profiler_sink.recommend_bare(kRead, no_facade, budget);
        if (dec.kind != ParallelismDecision::Kind::Sequential) {
            ::fixy::report(::fixy::Sink::Err,
                           "moved-into profiler should still recommend Sequential "
                           "for L1-resident; got kind={}\n",
                           static_cast<int>(dec.kind));
            ++failures;
        }
    }

    // The profiled form is the production-facing surface.  The proof of
    // origin carries no storage, so every field of the decision must
    // come through it unchanged.
    {
        WorkloadProfiler profiler = make_profiler();
        crucible::perf::Senses const no_facade = load_no_facade();

        const WorkBudget tiny_budget{
            .read_bytes = 1024,
            .write_bytes = 1024,
            .item_count = 256,
        };

        const ProfiledDecision profiled = profiler.recommend(kRead, no_facade, tiny_budget);
        if (profiled.value().kind != ParallelismDecision::Kind::Sequential) {
            ::fixy::report(::fixy::Sink::Err,
                           "recommend() on an L1-resident budget must yield a profiled "
                           "Sequential; got kind={} via .value()\n",
                           static_cast<int>(profiled.value().kind));
            ++failures;
        }

        // The reset clears the baseline, so the bare call sees the same
        // structural state the profiled one did.
        profiler.reset();
        const auto bare = profiler.recommend_bare(kRead, no_facade, tiny_budget);
        if (bare.kind != profiled.value().kind || bare.factor != profiled.value().factor) {
            ::fixy::report(::fixy::Sink::Err,
                           "recommend() and recommend_bare() must agree on "
                           "structural decision; bare=({},{}) profiled=({},{})\n",
                           static_cast<int>(bare.kind), bare.factor, static_cast<int>(profiled.value().kind),
                           profiled.value().factor);
            ++failures;
        }

        // The dispatch must reach the sequential body and hand it the
        // bare decision.
        bool seq_fired = false;
        bool par_fired = false;
        ParallelismDecision::Kind observed_kind = ParallelismDecision::Kind::Parallel;
        const ::fixy::BgDrainCtx bg_ctx{::foundation::effects::testing::bg()};
        // A fresh decision keeps this check independent of the one
        // above.
        const ProfiledDecision profiled2 = profiler.recommend(kRead, no_facade, tiny_budget);
        dispatch_workload_decision(
            bg_ctx, profiled2,
            /*seq_body=*/
            [&](const ParallelismDecision& d) noexcept {
                seq_fired = true;
                observed_kind = d.kind;
            },
            /*par_body=*/
            [&](const ParallelismDecision& d) noexcept {
                par_fired = true;
                observed_kind = d.kind;
            });
        if (!seq_fired) {
            ::fixy::report(::fixy::Sink::Err,
                           "dispatch_workload_decision must invoke seq_body "
                           "for Sequential decision (seq_fired={}, par_fired={})\n",
                           seq_fired, par_fired);
            ++failures;
        }
        if (par_fired) {
            ::fixy::report(::fixy::Sink::Err, "dispatch_workload_decision must not invoke par_body "
                                              "for Sequential decision\n");
            ++failures;
        }
        if (observed_kind != ParallelismDecision::Kind::Sequential) {
            ::fixy::report(::fixy::Sink::Err,
                           "dispatch_workload_decision body received the wrong kind: "
                           "{} (expected Sequential={})\n",
                           static_cast<int>(observed_kind), static_cast<int>(ParallelismDecision::Kind::Sequential));
            ++failures;
        }
    }

    if (failures == 0) {
        ::fixy::check::pass(kTest, "perf::WorkloadProfiler smoke OK\n");
    }
    return crucible::test::exit_code_of(failures, load_verdict);
}
