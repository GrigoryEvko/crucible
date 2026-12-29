#include <crucible/Vigil.h>
#include <crucible/warden/DeadlineWatchdog.h>
#include "thread_bound_probe.h"
#include "vigil_harness.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Effect.h>

#include "bounded_wait.h"
#include "watchdog_rig.h"

#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using crucible::SchemaHash;
using crucible::ShapeHash;
using crucible::warden::TimedVerdict;
using crucible::warden::VerdictLog;
using crucible::warden::WatchdogVerdict;

namespace {

crucible::TraceRing::Entry make_entry(SchemaHash schema_hash) {
    crucible::TraceRing::Entry e{};
    e.schema_hash = schema_hash;
    e.shape_hash = ShapeHash{0x1234};
    e.num_inputs = 1;
    e.num_outputs = 1;
    e.num_scalar_args = 0;
    e.op_flags = crucible::OpFlags{};
    return e;
}

crucible::TensorMeta make_meta() {
    crucible::TensorMeta m{};
    m.set_shape(::crucible::vector_tensor_shape(::crucible::tensor_dim(8)));
    m.dtype = crucible::ScalarType::Float;
    m.device_type = crucible::DeviceType::CPU;
    m.device_idx = -1;
    m.layout = crucible::Layout::Strided;
    m.data_ptr = crucible::external_data_ptr(nullptr);
    return m;
}

// Records one iteration of the model whose five schemas start at base.
void record_iteration(crucible::Vigil& vigil, std::uint64_t base) {
    constexpr std::uint64_t kModelOps = 5;
    const crucible::TensorMeta meta = make_meta();
    const ::fixy::FixedArray<crucible::TensorMeta, 2> io_metas{meta, meta};
    for (std::uint64_t position = 0; position < kModelOps; ++position) {
        const auto entry = make_entry(SchemaHash{base + position});
        const bool is_recorded = crucible::test::record_synthetic(vigil, entry, io_metas, 2);
        CRUCIBLE_TEST_ASSERT(kTest, is_recorded && "record_op must succeed (ring not full)");
    }
}

// Three iterations are the smallest input that yields one region: the
// detector confirms the boundary on the second match and creates the
// region on the third.  The flush then waits until on_region_ready has run.
void drive_one_region(crucible::Vigil& vigil) {
    for (int iteration = 0; iteration < 3; ++iteration)
        record_iteration(vigil, 0xAA00);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
}

// Waits for the first observation of the watchdog.  The publish stage gives the region
// to the foreground before it observes, so the wait for the region does not order the
// observation.
void wait_for_an_observation(crucible::Vigil const& vigil) {
    bounded_wait::wait_for("the publish stage observes the watchdog",
                           [&vigil] { return vigil.watchdog_log().last().is_observed(); });
}

// The observations of the watchdog of vigil.
[[nodiscard]] std::uint32_t observations_of(crucible::Vigil const& vigil) noexcept {
    VerdictLog const& log = vigil.watchdog_log();
    return log.count_of(WatchdogVerdict::NoData) + log.count_of(WatchdogVerdict::InsufficientData)
         + log.count_of(WatchdogVerdict::Healthy) + log.count_of(WatchdogVerdict::Downgrade);
}

// Records the model whose schemas start at base until the watchdog observed one time
// more.  Then the pipeline is empty, so no observation runs until the next op.
void drive_to_an_observation(crucible::Vigil& vigil, std::uint64_t base) {
    constexpr int kMostIterations = 12;
    std::uint32_t const before = observations_of(vigil);
    for (int iteration = 0; iteration < kMostIterations && observations_of(vigil) == before; ++iteration) {
        record_iteration(vigil, base);
        CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
    }
    bounded_wait::wait_for("a region of the model gives an observation",
                           [&vigil, before] { return observations_of(vigil) != before; });
    CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
}

void test_disabled_watchdog() {
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    CRUCIBLE_TEST_ASSERT(kTest, !vigil.watchdog_enabled() && "mint_vigil gives a Vigil with no watchdog");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watchdog_log().last() == TimedVerdict{}
                                    && "a Vigil with no watchdog gives the verdict of no observation");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watched_thread().is_none());
    CRUCIBLE_TEST_ASSERT(kTest, observations_of(vigil) == 0);

    drive_one_region(vigil);

    // The region callback ran on the background thread and skipped the
    // watchdog, so every counter must still read zero.
    CRUCIBLE_TEST_ASSERT(kTest, !vigil.watchdog_enabled());
    CRUCIBLE_TEST_ASSERT(kTest, observations_of(vigil) == 0 && "disabled watchdog must not increment any counter");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watchdog_log().last() == TimedVerdict{});
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watched_thread().is_none());

    // Reaching scope end without a crash is itself a claim: the
    // background thread joins before the members it borrows die.
}

void test_enabled_watchdog() {
    // The production policy allows ten misses over a sixty-second window.
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(startup, ::fixy::fs::RootPlan{});
    crucible::Vigil vigil =
        crucible::mint_vigil_with_deadline_watchdog(startup, {}, roots.ref(), ::crucible::warden::Policy::production());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watchdog_enabled());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watchdog_log().last() == TimedVerdict{});
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watched_thread().is_none() && "no thread took the producer claim yet");

    // This thread built the Vigil, and another thread records.  The watchdog must
    // follow the recorder.  The Vigil belongs to one thread in its type, so the probe
    // of the run-time claim gives its address to the other thread.
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::Atomic<std::uint64_t> address{::crucible::test::address_of_thread_bound(vigil)};
    ::fixy::Atomic<::fixy::process::ThreadId> recorder{::fixy::process::ThreadId{0}};
    bool const is_run =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [&address, &recorder]() noexcept {
            recorder.store_release(::fixy::process::current_thread(kTest));
            crucible::Vigil& carried = ::crucible::test::thread_bound_at<crucible::Vigil>(address.load_acquire());
            drive_one_region(carried);
            wait_for_an_observation(carried);
            CRUCIBLE_TEST_ASSERT(kTest, carried.watched_thread() == ::fixy::some(recorder.load_acquire()));
            carried.release_producer_claim();
        }).is_ok();
    CRUCIBLE_TEST_ASSERT(kTest, is_run);
    ::fixy::process::ThreadId const builder = ::fixy::process::current_thread(kTest);
    CRUCIBLE_TEST_ASSERT(kTest, recorder.load_acquire() != builder);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watched_thread().is_none() && "no thread holds the claim after a release");

    // The recorder waited for the observation, so the kernel gave the count of a live
    // thread.  The first count of a thread opens the window.
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watchdog_log().count_of(WatchdogVerdict::InsufficientData) >= 1
                                    && vigil.watchdog_log().count_of(WatchdogVerdict::NoData) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watchdog_log().last().is_observed());

    // A claim of this thread moves the watchdog to it.
    static_cast<void>(vigil.mint_producer_context());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watched_thread() == ::fixy::some(builder));

    // The watchdog ends after the background thread, which observes through it.
}

// The vessel takes the claim through try_claim_producer first.  That door notes the thread
// as the door of the context does.  A thread that the claim refuses notes nothing.
void test_each_door_of_the_claim_notes_its_thread() {
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(startup, ::fixy::fs::RootPlan{});
    crucible::Vigil vigil =
        crucible::mint_vigil_with_deadline_watchdog(startup, {}, roots.ref(), ::crucible::warden::Policy::production());
    ::fixy::process::ThreadId const self = ::fixy::process::current_thread(kTest);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.try_claim_producer());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watched_thread() == ::fixy::some(self));

    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::Atomic<std::uint64_t> address{::crucible::test::address_of_thread_bound(vigil)};
    ::fixy::Atomic<bool> is_refused{false};
    bool const is_run =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [&address, &is_refused]() noexcept {
            crucible::Vigil& carried = ::crucible::test::thread_bound_at<crucible::Vigil>(address.load_acquire());
            is_refused.store_release(!carried.try_claim_producer());
        }).is_ok();
    CRUCIBLE_TEST_ASSERT(kTest, is_run && is_refused.load_acquire());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watched_thread() == ::fixy::some(self));
}

// Takes the claim of vigil on another thread, gives it up there, and waits for the end of
// that thread.
void claim_on_another_thread(crucible::Vigil& vigil) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::Atomic<std::uint64_t> address{::crucible::test::address_of_thread_bound(vigil)};
    bool const is_run = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [&address]() noexcept {
                            crucible::Vigil& carried =
                                ::crucible::test::thread_bound_at<crucible::Vigil>(address.load_acquire());
                            CRUCIBLE_TEST_ASSERT(kTest, carried.try_claim_producer());
                            carried.release_producer_claim();
                        }).is_ok();
    CRUCIBLE_TEST_ASSERT(kTest, is_run);
}

// One thread records, gives its claim up, and records again.  Its count rose by 1,000 in the
// time between, when it computed with no claim or when another thread recorded.  The
// watchdog must not judge that time: neither a Downgrade for its preemptions, nor a Healthy
// for a window that goes on over it.  Before that, the same rise inside the first claim is a
// Downgrade, so the planted count does reach the verdict.
void test_a_claim_that_returns_opens_a_window(bool is_taken_between) {
    crucible::test::PlantedThreadCounts const planted{};
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, ::fixy::fs::RootPlan{});
    crucible::Vigil vigil = crucible::mint_vigil_with_deadline_watchdog(
        startup, {}, roots.ref(), ::crucible::warden::Policy::production(), planted.folder());
    VerdictLog const& log = vigil.watchdog_log();
    ::crucible::warden::RecordingThread const self = crucible::test::this_recording_thread();

    planted.plant(self, 0);
    drive_to_an_observation(vigil, 0xAA00);
    CRUCIBLE_TEST_ASSERT(kTest, log.last().verdict_when_observed() == WatchdogVerdict::InsufficientData);
    planted.plant(self, 1000);
    drive_to_an_observation(vigil, 0xBB00);
    CRUCIBLE_TEST_ASSERT(kTest, log.last().verdict_when_observed() == WatchdogVerdict::Downgrade);
    std::uint32_t const downgrades = log.count_of(WatchdogVerdict::Downgrade);

    vigil.release_producer_claim();
    if (is_taken_between) claim_on_another_thread(vigil);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watched_thread().is_none());
    planted.plant(self, 2000);
    drive_to_an_observation(vigil, 0xCC00);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watched_thread() == ::fixy::some(::fixy::process::current_thread(kTest)));
    CRUCIBLE_TEST_ASSERT(kTest, log.last().verdict_when_observed() == WatchdogVerdict::InsufficientData);
    CRUCIBLE_TEST_ASSERT(kTest, log.count_of(WatchdogVerdict::Downgrade) == downgrades
                                    && log.count_of(WatchdogVerdict::Healthy) == 0
                                    && log.count_of(WatchdogVerdict::NoData) == 0);
}

// The publish stage can observe a region after the recorder released its claim.  The
// preemptions of the thread after the release are no work of a recorder, so they make no
// Downgrade.  The stage can also observe before the release, and then it finds a count
// within the budget.  Each other time is a time of no recorder or of a changed claim, and it
// gives NoData, also when it meets the file while this thread plants it.
void test_a_region_after_a_release_is_no_downgrade() {
    constexpr int kRounds = 8;
    for (int round = 0; round < kRounds; ++round) {
        crucible::test::PlantedThreadCounts const planted{};
        ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
        ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, ::fixy::fs::RootPlan{});
        crucible::Vigil vigil = crucible::mint_vigil_with_deadline_watchdog(
            startup, {}, roots.ref(), ::crucible::warden::Policy::production(), planted.folder());
        ::crucible::warden::RecordingThread const self = crucible::test::this_recording_thread();
        planted.plant(self, 0);
        drive_to_an_observation(vigil, 0xAA00);

        constexpr int kIterations = 6;
        for (int iteration = 0; iteration < kIterations; ++iteration)
            record_iteration(vigil, 0xBB00);
        vigil.release_producer_claim();
        planted.plant(self, 1000);
        CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
        VerdictLog const& log = vigil.watchdog_log();
        CRUCIBLE_TEST_ASSERT(kTest, log.count_of(WatchdogVerdict::Downgrade) == 0
                                        && log.count_of(WatchdogVerdict::Healthy) == 0);
    }
}

}  // anonymous namespace

int main() {
    test_disabled_watchdog();
    test_enabled_watchdog();
    test_each_door_of_the_claim_notes_its_thread();
    test_a_claim_that_returns_opens_a_window(false);
    test_a_claim_that_returns_opens_a_window(true);
    test_a_region_after_a_release_is_no_downgrade();
    ::fixy::check::pass(kTest, "test_vigil_deadline_watchdog: all tests passed\n");
    return 0;
}
