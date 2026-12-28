// Loading the observation facades is allowed to succeed only in part,
// because the privileges needed are not always present.  A load
// therefore always yields an object, and the coverage report is what
// says which facades came up.  The runtime half of this file only
// builds where the kernel support does.

#include <crucible/perf/Senses.h>

#include <type_traits>
#include <utility>
#include "perf_capabilities.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

static_assert(!std::is_copy_constructible_v<crucible::perf::Senses>,
              "The aggregate owns eight kernel objects and seven mappings, so a "
              "copy would close each of them twice.");
static_assert(std::is_move_constructible_v<crucible::perf::Senses>,
              "The aggregate must be movable, so that a factory can return one "
              "by value.");
static_assert(!std::is_copy_assignable_v<crucible::perf::Senses>);
static_assert(std::is_move_assignable_v<crucible::perf::Senses>);

static_assert(crucible::perf::SensesMask{}.any() == false, "default-constructed SensesMask selects nothing");
static_assert(crucible::perf::SensesMask::all().any() == true, "SensesMask::all() selects each facade of the product");
static_assert(crucible::perf::SensesMask::all().sense_hub == true);
static_assert(crucible::perf::SensesMask::all().sched_switch == true);
static_assert(crucible::perf::SensesMask::all().pmu_sample == true);
static_assert(crucible::perf::SensesMask::all().lock_contention == true);
static_assert(crucible::perf::SensesMask::all().syscall_latency == true);
// The two facades that read kernel type information sit alongside the
// five older ones, so that loading everything means all seven.
static_assert(crucible::perf::SensesMask::all().sched_tp_btf == true);
static_assert(crucible::perf::SensesMask::all().syscall_tp_btf == true);
// The steal clock is a facade of the benches and their tools, so the product
// that loads all() loads no program of it.
static_assert(crucible::perf::SensesMask::all().steal_clock == false,
              "SensesMask::all() must not select the steal clock, which only a bench loads");
static_assert(crucible::perf::SensesMask{.steal_clock = true}.any(), "a mask of the steal clock alone selects it");

static_assert(sizeof(crucible::perf::SensesMask) <= 4, "The mask is eight single-bit fields and must stay packed.  "
                                                       "Anything larger means the packing was lost.");

static_assert(crucible::perf::CoverageReport{}.attached_count() == 0,
              "default-constructed CoverageReport reports zero attachments");

// The two constants below come in through the include graph and are
// unused otherwise, which is an error under the project's warning
// flags.  Asserting their defining relation acknowledges them.
static_assert(crucible::perf::TIMELINE_MASK == 4095, "TIMELINE_MASK = TIMELINE_CAPACITY - 1; assumes power-of-two "
                                                     "capacity so slot = idx & mask is one bitwise AND");
static_assert(crucible::perf::PMU_SAMPLE_MASK == crucible::perf::PMU_SAMPLE_CAPACITY - 1,
              "PMU_SAMPLE_MASK = capacity - 1; assumes power-of-two");

}  // anonymous namespace

int main() {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    // The probe of each tracepoint reads beneath the sys root of this set.
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(startup, ::fixy::fs::RootPlan{});
    auto s = crucible::perf::Senses::load_all(startup, roots.ref(), crucible::perf::kQuietLoad);
    static_assert(std::is_same_v<decltype(s), crucible::perf::Senses>);

    // For every facade, the coverage report and the accessor must
    // agree about whether it came up.
    const auto cov = s.coverage();
    if ((cov.sense_hub_attached) != (s.sense_hub().is_some())) {
        ::fixy::report(::fixy::Sink::Err,
                       "Senses: coverage.sense_hub_attached ({}) disagrees with "
                       "sense_hub().is_some() ({})\n",
                       cov.sense_hub_attached, s.sense_hub().is_some());
        return 1;
    }
    if ((cov.sched_switch_attached) != (s.sched_switch().is_some())) {
        ::fixy::report(::fixy::Sink::Err, "Senses: sched_switch coverage mismatch\n");
        return 1;
    }
    if ((cov.pmu_sample_attached) != (s.pmu_sample().is_some())) {
        ::fixy::report(::fixy::Sink::Err, "Senses: pmu_sample coverage mismatch\n");
        return 1;
    }
    if ((cov.lock_contention_attached) != (s.lock_contention().is_some())) {
        ::fixy::report(::fixy::Sink::Err, "Senses: lock_contention coverage mismatch\n");
        return 1;
    }
    if ((cov.syscall_latency_attached) != (s.syscall_latency().is_some())) {
        ::fixy::report(::fixy::Sink::Err, "Senses: syscall_latency coverage mismatch\n");
        return 1;
    }
    if ((cov.sched_tp_btf_attached) != (s.sched_tp_btf().is_some())) {
        ::fixy::report(::fixy::Sink::Err, "Senses: sched_tp_btf coverage mismatch\n");
        return 1;
    }
    if ((cov.syscall_tp_btf_attached) != (s.syscall_tp_btf().is_some())) {
        ::fixy::report(::fixy::Sink::Err, "Senses: syscall_tp_btf coverage mismatch\n");
        return 1;
    }
    // load_all loads the facades of the product, and the steal clock is no
    // facade of the product.
    if (s.steal_clock().is_some() || cov.steal_clock_attached) {
        ::fixy::report(::fixy::Sink::Err, "Senses::load_all loaded the steal clock, which only a bench loads\n");
        return 1;
    }
    if (cov.attached_count() > 7) {
        ::fixy::report(::fixy::Sink::Err,
                       "Senses: attached_count out of range "
                       "(have 7 facades, got {})\n",
                       cov.attached_count());
        return 1;
    }
    // A process with the BPF capabilities loads each of the seven facades.
    // A process without them loads none, runs the checks of the empty
    // senses below, and ends with one skip line.
    bool const is_each_loaded = cov.attached_count() == 7;
    if (!is_each_loaded && crucible::test::can_load_bpf()) {
        return crucible::test::verdict_of_no_load("perf::Senses::load_all()");
    }

    // Loading a subset must leave every facade outside the mask
    // unloaded.
    auto sub = crucible::perf::Senses::load_subset(startup, roots.ref(),
                                                   crucible::perf::SensesMask{
                                                       .sense_hub = true,
                                                       .pmu_sample = true,
                                                   },
                                                   crucible::perf::kQuietLoad);
    const auto sub_cov = sub.coverage();
    if (sub.sched_switch().is_some() || sub_cov.sched_switch_attached) {
        ::fixy::report(::fixy::Sink::Err, "Senses::load_subset masked off sched_switch but it's loaded\n");
        return 1;
    }
    if (sub.lock_contention().is_some() || sub_cov.lock_contention_attached) {
        ::fixy::report(::fixy::Sink::Err, "Senses::load_subset masked off lock_contention but it's loaded\n");
        return 1;
    }
    if (sub.syscall_latency().is_some() || sub_cov.syscall_latency_attached) {
        ::fixy::report(::fixy::Sink::Err, "Senses::load_subset masked off syscall_latency but it's loaded\n");
        return 1;
    }
    if (sub.sched_tp_btf().is_some() || sub_cov.sched_tp_btf_attached) {
        ::fixy::report(::fixy::Sink::Err, "Senses::load_subset masked off sched_tp_btf but it's loaded\n");
        return 1;
    }
    if (sub.syscall_tp_btf().is_some() || sub_cov.syscall_tp_btf_attached) {
        ::fixy::report(::fixy::Sink::Err, "Senses::load_subset masked off syscall_tp_btf but it's loaded\n");
        return 1;
    }
    if (sub.steal_clock().is_some() || sub_cov.steal_clock_attached) {
        ::fixy::report(::fixy::Sink::Err, "Senses::load_subset masked off steal_clock but it is loaded\n");
        return 1;
    }
    // The two facades inside the mask may still have failed to load,
    // for want of privileges.  Success is not asserted here; the
    // coverage report is what says what happened.

    // A move transfers ownership, so the source must be left holding
    // nothing.  That does not come for free: moving an optional member
    // moves the value it contains and leaves the source engaged, so
    // the source has to be emptied explicitly.
    auto moved_into = std::move(s);
    const auto moved_from_cov = s.coverage();
    if (moved_from_cov.attached_count() != 0u) {
        ::fixy::report(::fixy::Sink::Err, "Senses moved-from must report zero attachments; got {}\n",
                       moved_from_cov.attached_count());
        return 1;
    }
    if (s.sense_hub().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: moved-from sense_hub() not null\n");
        return 1;
    }
    if (s.sched_switch().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: moved-from sched_switch() not null\n");
        return 1;
    }
    if (s.pmu_sample().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: moved-from pmu_sample() not null\n");
        return 1;
    }
    if (s.lock_contention().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: moved-from lock_contention() not null\n");
        return 1;
    }
    if (s.syscall_latency().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: moved-from syscall_latency() not null\n");
        return 1;
    }
    if (s.sched_tp_btf().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: moved-from sched_tp_btf() not null\n");
        return 1;
    }
    if (s.syscall_tp_btf().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: moved-from syscall_tp_btf() not null\n");
        return 1;
    }
    if (s.steal_clock().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: moved-from steal_clock() is not none\n");
        return 1;
    }

    // Move assignment owes the same guarantee as move construction,
    // and it is a separate piece of code, so it is checked separately.
    auto reloaded = crucible::perf::Senses::load_all(startup, roots.ref(), crucible::perf::kQuietLoad);
    auto assigned_into =
        crucible::perf::Senses::load_subset(startup, roots.ref(), crucible::perf::SensesMask{},
                                            crucible::perf::kQuietLoad);  // empty mask — target starts disengaged
    assigned_into = std::move(reloaded);
    const auto reloaded_cov = reloaded.coverage();
    if (reloaded_cov.attached_count() != 0u) {
        ::fixy::report(::fixy::Sink::Err, "Senses move-assigned-from must report zero attachments; got {}\n",
                       reloaded_cov.attached_count());
        return 1;
    }
    if (reloaded.sense_hub().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: move-assigned-from sense_hub() not null\n");
        return 1;
    }
    if (reloaded.sched_switch().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: move-assigned-from sched_switch() not null\n");
        return 1;
    }
    if (reloaded.pmu_sample().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: move-assigned-from pmu_sample() not null\n");
        return 1;
    }
    if (reloaded.lock_contention().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: move-assigned-from lock_contention() not null\n");
        return 1;
    }
    if (reloaded.syscall_latency().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: move-assigned-from syscall_latency() not null\n");
        return 1;
    }
    if (reloaded.sched_tp_btf().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: move-assigned-from sched_tp_btf() not null\n");
        return 1;
    }
    if (reloaded.syscall_tp_btf().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: move-assigned-from syscall_tp_btf() not null\n");
        return 1;
    }
    if (reloaded.steal_clock().is_some()) {
        ::fixy::report(::fixy::Sink::Err, "Senses: move-assigned-from steal_clock() is not none\n");
        return 1;
    }

    // Assigning an object to itself must leave it intact.  Two things
    // give that here.  A self-assignment guard returns early, and even
    // without it the body is safe, because it moves the state out into
    // a temporary and back into the same address.  A body written the
    // other way round, clearing first and moving second, would destroy
    // the state before the move could rescue it, which is the
    // regression this check exists to catch.  The kind self-move of the
    // rule must-consume refuses a self-move that one function names, so the
    // check moves the object into itself through two names.
    const auto pre_self_move_count = assigned_into.coverage().attached_count();
    const auto move_into = [] [[gnu::noinline]] (auto& target, auto& source) noexcept { target = std::move(source); };
    move_into(assigned_into, assigned_into);
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[move-object-itself](moved-use): a move of an object into itself through two names keeps the object")
    const auto post_self_move_count = assigned_into.coverage().attached_count();
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    if (pre_self_move_count != post_self_move_count) {
        ::fixy::report(::fixy::Sink::Err,
                       "self-assignment perturbed the state: {} attached became "
                       "{}, which must not change\n",
                       pre_self_move_count, post_self_move_count);
        return 1;
    }

    (void)moved_into;
    (void)assigned_into;
    if (!is_each_loaded) return crucible::test::verdict_of_no_load("perf::Senses::load_all()");
    ::fixy::check::pass(kTest, "perf::Senses smoke OK\n");
    return 0;
#else
    return crucible::test::verdict_of_no_substrate("perf::Senses::load_all()");
#endif
}
