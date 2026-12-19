// The wakes of the record path.  A record that finds the drain stage parked
// pays one futex wake, and the drain counts the park that the record ended
// (BackgroundThread::drain_record_wakes).
//
// The first test gives the drain a spin that outlasts each gap of the
// producer (fix_drain_budget), so a steady loop of records after the first
// record makes no wake.  The second test gives the drain no spin, waits until
// the drain sleeps, and records one op: the drain counts one wake.  Each test
// waits for the pipeline with a sleep, so no assert reads a clock.  The
// fixture neg_background_thread_drain_budget_without_test shows that only a
// context that owns Test fixes the budget.

#include <crucible/BackgroundThread.h>
#include <crucible/TraceRing.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/SpinBudget.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WaitBudget.h>

#include "test_harness.h"
#include "trace_rig.h"
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr auto kAlloc = ::foundation::effects::testing::test().alloc;

using crucible::BackgroundThread;
using crucible::MetaIndex;
using crucible::TraceRing;
using crucible::test::TraceRig;
namespace os = ::foundation::os;

constexpr uint64_t kPeriod = 5;
constexpr uint64_t kSchemaBase = 0x300;
constexpr uint64_t kPollNanos = 100000;
constexpr uint64_t kSteadyOps = 4000;

[[nodiscard]] ::fixy::InitLoadCtx startup() noexcept {
    return ::fixy::InitLoadCtx{::foundation::effects::testing::init()};
}

[[nodiscard]] ::foundation::effects::cap::Nondet nondet() noexcept {
    return ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(kTest);
}

// Records count ops of a loop of kPeriod ops, from the op at index first.
// Returns the index after the last op.
uint64_t record_ops(TraceRig& rig, uint64_t first, uint64_t count) {
    uint64_t index = first;
    for (uint64_t const end = first + count; index < end; ++index) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{kSchemaBase + index % kPeriod};
        entry.shape_hash = crucible::ShapeHash{0x400 + index % kPeriod};
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, MetaIndex::none()));
    }
    return index;
}

// Waits until the pipeline processed each op of the ring.
void wait_for_pipeline(BackgroundThread const& bt, TraceRig const& rig) {
    auto const pause = ::fixy::time::mint_bounded_sleep<kPollNanos>(kTest);
    while (bt.total_processed.load_acquire() < rig.ring_total_produced())
        static_cast<void>(pause.sleep_for(kPollNanos));
}

// Waits until the drain stage sleeps on the word of the ring.
void wait_for_drain_sleep(TraceRig const& rig, uint32_t sleeps_before) {
    auto const pause = ::fixy::time::mint_bounded_sleep<kPollNanos>(kTest);
    while (rig.ring_consumer_sleeps() == sleeps_before)
        static_cast<void>(pause.sleep_for(kPollNanos));
}

// The spin of the drain of the steady test, about 4 s: far more than the
// steady loop takes, and a bound on the time that a drain of a broken test
// burns.
constexpr ::fixy::time::SpinBudget kAwakeSpin{uint32_t{4000000000U}};

// A spin of kAwakeSpin at the rate of the process, and no sign of a lost
// core: the drain stays awake for the whole steady loop.
[[nodiscard]] os::WaitBudget awake_budget() noexcept {
    return os::WaitBudget::of(
        os::SpinCounterTicks{::fixy::time::ticks_of(::fixy::time::tick_rate_of_process(nondet()), kAwakeSpin).raw()},
        os::SpinPauses{uint32_t{64}}, os::SpinCounterTicks{uint64_t{0}});
}

// The first record can find the drain parked, and pays at most one wake.  The
// loop after it finds the drain awake, and pays none.
void test_a_steady_loop_wakes_no_drain() {
    TraceRig rig{};
    crucible::with_background_thread(kAlloc, rig.ring_side(), rig.log_side(), {},
                                     [&rig](BackgroundThread const& bt, auto stopped) noexcept {
                                         stopped.fix_drain_budget(kTest, awake_budget());
                                         auto running = std::move(stopped).start(startup());
                                         uint64_t const next = record_ops(rig, 0, 1);
                                         wait_for_pipeline(bt, rig);
                                         uint64_t const after_first = bt.drain_record_wakes(nondet());
                                         CRUCIBLE_TEST_ASSERT(kTest, after_first <= 1);

                                         static_cast<void>(record_ops(rig, next, kSteadyOps));
                                         wait_for_pipeline(bt, rig);
                                         CRUCIBLE_TEST_ASSERT(kTest, bt.drain_record_wakes(nondet()) == after_first);
                                         static_cast<void>(std::move(running).stop());
                                     });
}

// With no spin, the drain parks at once.  A record after the drain sleeps
// ends the park, and the drain counts one wake.
void test_a_record_after_a_park_pays_one_wake() {
    TraceRig rig{};
    crucible::with_background_thread(kAlloc, rig.ring_side(), rig.log_side(), {},
                                     [&rig](BackgroundThread const& bt, auto stopped) noexcept {
                                         stopped.fix_drain_budget(kTest, os::WaitBudget::zero());
                                         auto running = std::move(stopped).start(startup());
                                         wait_for_drain_sleep(rig, 0);
                                         uint64_t const before = bt.drain_record_wakes(nondet());
                                         static_cast<void>(record_ops(rig, 0, 1));
                                         wait_for_pipeline(bt, rig);
                                         CRUCIBLE_TEST_ASSERT(kTest, bt.drain_record_wakes(nondet()) == before + 1);
                                         static_cast<void>(std::move(running).stop());
                                     });
}

}  // namespace

int main() {
    test_a_steady_loop_wakes_no_drain();
    test_a_record_after_a_park_pays_one_wake();
    ::fixy::check::pass(kTest, "test_background_thread_record_wakes: all PASSED\n");
    return 0;
}
