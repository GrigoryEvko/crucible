// The wakes of the record path and the wait of the drain stage.  A record that
// finds the drain parked at the position that it reached pays one futex wake,
// and the drain counts the park that the record ended
// (BackgroundThread::drain_record_wakes).  The ring counts each futex wake of
// its word, also the one that the exit of a forward or a flush pays
// (TraceRing::consumer_wakes).
//
// The first test gives the drain a spin that outlasts each gap of the
// producer (fix_drain_budget), so a steady loop of records after the first
// record makes no wake.  Each other test gives the drain no spin and waits
// until the drain sleeps before each step that can wake it.  A fixed budget
// also takes the deadline from the waits of the drain, so no test here depends
// on a clock.  Each test waits for the pipeline with a sleep, and no assert
// reads a clock.  The fixture neg_background_thread_drain_budget_without_test
// shows that only a context that owns Test fixes the budget.

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/SpinBudget.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WaitBudget.h>

#include "trace_rig.h"
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr auto kAlloc = ::foundation::effects::testing::test().alloc;

using crucible::BackgroundThread;
using crucible::IterationDetector;
using crucible::MetaIndex;
using crucible::MetaLog;
using crucible::TraceRing;
using crucible::test::TraceRig;
namespace os = ::foundation::os;

constexpr uint64_t kPeriod = 5;
constexpr uint64_t kSchemaBase = 0x300;
constexpr uint64_t kPollNanos = 100000;
constexpr uint64_t kSteadyOps = 4000;
constexpr uint64_t kForwards = 6;
constexpr uint32_t kForwardOps = 40;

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

// Records the op of a forward at the position.  No two ops of one forward are equal.
void record_forward_op(TraceRig& rig, uint32_t position) {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{0x500 + position};
    entry.shape_hash = crucible::ShapeHash{0x600 + position};
    CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, MetaIndex::none()));
}

void enter_forward(BackgroundThread const& bt, TraceRig const& rig) {
    bt.note_mark(IterationDetector::MarkKind::forward_entry, rig.ring_total_produced());
}

void exit_forward(BackgroundThread const& bt, TraceRig const& rig) {
    bt.note_exit({.length = kForwardOps, .model = IterationDetector::ModelNumber{3}, .is_whole = true, .use = {}},
                 rig.ring_total_produced());
}

// Waits until the condition holds.
template <class Condition>
void wait_until(Condition const& condition) {
    auto const pause = ::fixy::time::mint_bounded_sleep<kPollNanos>(kTest);
    while (!condition())
        static_cast<void>(pause.sleep_for(kPollNanos));
}

// Waits until the pipeline processed each op of the ring.
void wait_for_pipeline(BackgroundThread const& bt, TraceRig const& rig) {
    wait_until([&bt, &rig]() noexcept { return bt.total_processed.load_acquire() >= rig.ring_total_produced(); });
}

// Waits until the drain stage sleeps on the word of the ring.  Each wake of a
// test meets a drain that sleeps, so each wake ends one sleep, and the drain
// sleeps when it began one sleep more.  A test calls it before each step that can
// wake the drain.  A wake between the mark of a park and its sleep counts with no
// sleep, and then this wait never ends.
void wait_for_drain_sleep(TraceRig const& rig) {
    wait_until([&rig]() noexcept { return rig.ring_consumer_sleeps() - rig.ring_consumer_wakes() == 1; });
}

// Runs the body with a running pipeline whose drain has no spin and no
// deadline, and stops the pipeline.
template <class Body>
void with_parked_drain(TraceRig& rig, Body const& body) {
    crucible::with_background_thread(kAlloc, rig.ring_side(), rig.log_side(), {},
                                     [&body](BackgroundThread const& bt, auto stopped) noexcept {
                                         stopped.fix_drain_budget(kTest, os::WaitBudget::zero());
                                         auto running = std::move(stopped).start(startup());
                                         body(bt);
                                         static_cast<void>(std::move(running).stop());
                                     });
}

// The spin of the drain of the steady test, about 4 s: far more than the
// steady loop takes, and a bound on the time that a drain of a broken test
// burns.
constexpr ::fixy::time::SpinBudget kAwakeSpin{uint32_t{4000000000U}};

// A spin of kAwakeSpin at the rate of the process, and no sign of a lost
// core: the drain stays awake for the whole steady loop.
[[nodiscard]] os::WaitBudget awake_budget() noexcept {
    return os::WaitBudget::of(
        os::SpinCounterTicks{::fixy::time::ticks_of(os::tick_rate_of_process(nondet()), kAwakeSpin).raw()},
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
    with_parked_drain(rig, [&rig](BackgroundThread const& bt) noexcept {
        wait_for_drain_sleep(rig);
        uint64_t const before = bt.drain_record_wakes(nondet());
        static_cast<void>(record_ops(rig, 0, 1));
        wait_for_pipeline(bt, rig);
        CRUCIBLE_TEST_ASSERT(kTest, bt.drain_record_wakes(nondet()) == before + 1);
    });
}

// A steady loop of forwards pays at most one wake for each forward.  The drain
// sleeps before each record, as it does for a program whose ops come far apart,
// so a drain that waits for one op would cost each record a wake.  The first
// record finds an idle drain and wakes it.  Then only the exits wake it.
void test_a_loop_of_forwards_pays_one_wake_for_each() {
    TraceRig rig{};
    with_parked_drain(rig, [&rig](BackgroundThread const& bt) noexcept {
        for (uint64_t forward = 0; forward < kForwards; ++forward) {
            enter_forward(bt, rig);
            for (uint32_t position = 0; position < kForwardOps; ++position) {
                wait_for_drain_sleep(rig);
                record_forward_op(rig, position);
            }
            wait_for_drain_sleep(rig);
            exit_forward(bt, rig);
        }
        wait_for_drain_sleep(rig);
        CRUCIBLE_TEST_ASSERT(kTest, rig.ring_consumer_wakes() <= 1 + kForwards);
        CRUCIBLE_TEST_ASSERT(kTest, bt.drain_record_wakes(nondet()) == 1);
        wait_for_pipeline(bt, rig);
    });
}

[[nodiscard]] uint32_t iterations(BackgroundThread const& bt) noexcept { return bt.iterations_completed.get(); }

// Records two forwards.  The exit of each one comes after a flush, so the
// pipeline processed the last op of the forward before it.
void record_two_drained_forwards(BackgroundThread const& bt, TraceRig& rig) {
    for (uint32_t forward = 0; forward < 2; ++forward) {
        enter_forward(bt, rig);
        for (uint32_t position = 0; position < kForwardOps; ++position)
            record_forward_op(rig, position);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, iterations(bt) == 0);
        exit_forward(bt, rig);
    }
}

// The exit of a forward comes after the pipeline processed the last op of the
// forward.  The region of the forward waits for no op after it.  Each forward
// after the first one is an iteration.
void test_an_exit_after_its_last_op_cuts_its_forward(bool stops_at_once) {
    TraceRig rig{};
    crucible::with_background_thread(kAlloc, rig.ring_side(), rig.log_side(), {},
                                     [&rig, stops_at_once](BackgroundThread const& bt, auto stopped) noexcept {
                                         stopped.fix_drain_budget(kTest, os::WaitBudget::zero());
                                         auto running = std::move(stopped).start(startup());
                                         record_two_drained_forwards(bt, rig);
                                         if (!stops_at_once)
                                             wait_until([&bt]() noexcept { return iterations(bt) == 1; });
                                         static_cast<void>(std::move(running).stop());
                                         CRUCIBLE_TEST_ASSERT(kTest, iterations(bt) == 1);
                                     });
}

// The exit of a forward that a region replayed, and the exit of a forward that
// is not whole, give no region.  They find a drain that sleeps, and they leave
// it asleep.
void test_an_exit_that_gives_no_region_wakes_no_drain() {
    TraceRig rig{};
    with_parked_drain(rig, [&rig](BackgroundThread const& bt) noexcept {
        for (uint64_t position = 0; position < 3; ++position) {
            wait_for_drain_sleep(rig);
            static_cast<void>(record_ops(rig, position, 1));
        }
        wait_for_drain_sleep(rig);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        wait_for_drain_sleep(rig);
        uint32_t const wakes = rig.ring_consumer_wakes();
        for (bool const is_whole : ::fixy::FixedArray<bool, 2>{false, true})
            bt.note_exit({.length = is_whole ? 0U : 3U,
                          .model = IterationDetector::ModelNumber{3},
                          .is_whole = is_whole,
                          .use = {}},
                         rig.ring_total_produced());
        CRUCIBLE_TEST_ASSERT(kTest, rig.ring_consumer_wakes() == wakes);
    });
}

// An ask gets each op that its caller recorded before it, also when they fill
// more than one batch: the drain empties the ring before it waits again.
void test_an_ask_gets_more_than_one_batch() {
    TraceRig rig{};
    crucible::with_background_thread(kAlloc, rig.ring_side(), rig.log_side(), {},
                                     [&rig](BackgroundThread const& bt, auto stopped) noexcept {
                                         stopped.fix_drain_budget(kTest, os::WaitBudget::zero());
                                         static_cast<void>(record_ops(rig, 0, 2 * BackgroundThread::BATCH_SIZE + 3));
                                         exit_forward(bt, rig);
                                         auto running = std::move(stopped).start(startup());
                                         wait_for_pipeline(bt, rig);
                                         static_cast<void>(std::move(running).stop());
                                     });
}

// The ops that wait for a full batch hold at most one segment of the metadata
// log, also when each op holds the most tensors that an op can hold.  So the
// wait passes neither the smallest log nor the lead of the provisioner.
void test_a_full_batch_of_large_ops_fits_the_log() {
    constexpr uint32_t kRecords = crucible::kMaxOpRecords;
    TraceRig rig{};
    ::fixy::FixedList<crucible::TensorMeta, kRecords> records{};
    for (uint32_t record = 0; record < kRecords; ++record)
        static_cast<void>(records.append(crucible::TensorMeta{}).expect("the list holds the records of one op"));
    auto const record_large_op = [&rig, &records](uint32_t position) {
        MetaIndex const start = rig.append_metas(records.view());
        CRUCIBLE_TEST_ASSERT(kTest, start != MetaIndex::none());
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x900 + position};
        entry.num_inputs = crucible::kMaxOpInputs;
        entry.num_outputs = crucible::kMaxOpOutputs;
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, start));
    };
    with_parked_drain(rig, [&rig, &record_large_op](BackgroundThread const&) noexcept {
        wait_for_drain_sleep(rig);
        record_large_op(0);
        wait_for_drain_sleep(rig);
        uint32_t const wakes = rig.ring_consumer_wakes();
        uint32_t waiting = 0;
        while (rig.ring_consumer_wakes() == wakes)
            record_large_op(++waiting);
        CRUCIBLE_TEST_ASSERT(kTest, uint64_t{waiting} * kRecords <= MetaLog::SEGMENT_RECORDS);
        CRUCIBLE_TEST_ASSERT(kTest, waiting > 1);
    });
}

}  // namespace

int main() {
    test_a_steady_loop_wakes_no_drain();
    test_a_record_after_a_park_pays_one_wake();
    test_a_loop_of_forwards_pays_one_wake_for_each();
    test_an_exit_after_its_last_op_cuts_its_forward(true);
    test_an_exit_after_its_last_op_cuts_its_forward(false);
    test_an_exit_that_gives_no_region_wakes_no_drain();
    test_an_ask_gets_more_than_one_batch();
    test_a_full_batch_of_large_ops_fits_the_log();
    ::fixy::check::pass(kTest, "test_background_thread_record_wakes: all PASSED\n");
    return 0;
}
