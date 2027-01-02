// A trace ring that refuses ops gives no region of a wrong iteration.
//
// The foreground records with no wait, so a full ring refuses an op, and the
// op leaves no mark in the ring.  The stream that the pipeline reads then has
// a gap.  The test records more ops than the ring holds before the pipeline
// starts, so no stage drains the ring.  The gap is not a whole number of
// iterations, so one iteration that the pipeline reads misses some ops.  The
// queue of uncompiled regions holds the last regions that the pipeline
// published, those around the gap too.  The ops of each must be one
// iteration of the loop, each op in the order of the loop.

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/ScalarTail.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Ctx.h>
#include <fixy/os/Time.h>

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WaitBudget.h>
#include "test_harness.h"
#include "trace_rig.h"
#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using crucible::BackgroundThread;
using crucible::MetaIndex;
using crucible::TraceRing;
using crucible::test::TraceRig;

namespace {

// The ops of one iteration of the loop.  The count does not divide the
// capacity of the ring, so a gap cuts an iteration.
constexpr uint64_t kPeriod = 7;
// The ops that the full ring refuses.  The count is not a multiple of the
// period.
constexpr uint64_t kRefused = 1000;
constexpr uint64_t kSchemaBase = 0x100;
constexpr uint64_t kPollNanos = 100000;
// The iterations after the gap.  The queue of uncompiled regions holds 64,
// so it holds each region after the gap and the regions just before it.
constexpr uint64_t kIterationsAfterGap = 40;

[[nodiscard]] bool is_one_iteration(::fixy::View<crucible::TraceEntry const> ops) noexcept {
    if (ops.size() != kPeriod) return false;
    bool is_first = true;
    uint64_t expected = 0;
    for (const crucible::TraceEntry& op : ops) {
        const uint64_t position = op.schema_hash.raw() - kSchemaBase;
        if (position >= kPeriod) return false;
        if (!is_first && position != expected) return false;
        is_first = false;
        expected = (position + 1) % kPeriod;
    }
    return true;
}

// Records the op at position index of the endless loop.  Returns false when
// the ring refused it.
bool record(TraceRig& rig, uint64_t index) {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{kSchemaBase + index % kPeriod};
    entry.shape_hash = crucible::ShapeHash{0x200 + index % kPeriod};
    return rig.append_entry(entry, MetaIndex::none());
}

// Waits until the pipeline processed each op of the ring.
void wait_for_pipeline(BackgroundThread const& bt, TraceRig const& rig) {
    const fixy::TestRunnerCtx runner{foundation::effects::testing::test()};
    const auto pause = fixy::time::mint_bounded_sleep<kPollNanos>(runner);
    while (bt.total_processed.load_acquire() < rig.ring_total_produced())
        (void)pause.sleep_for(kPollNanos);
}

template <class Stopped>
void check_refused_ops(TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
    // No pipeline runs, so the ring takes CAPACITY ops of the loop and
    // refuses the rest.  The program goes on, so the index counts each
    // refused op.
    uint64_t index = 0;
    uint64_t refused = 0;
    for (const uint64_t end = TraceRing::CAPACITY + kRefused; index < end; ++index) {
        if (!record(rig, index)) ++refused;
    }
    CRUCIBLE_TEST_ASSERT(kTest, refused == kRefused);

    // The pipeline publishes the regions of the iterations in the full ring.
    auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    wait_for_pipeline(bt, rig);
    const uint64_t regions_before_gap = bt.uncompiled_regions().total();

    // The loop goes on after the gap, and the pipeline reads the stream with
    // the gap.
    for (const uint64_t end = index + kIterationsAfterGap * kPeriod; index < end; ++index)
        CRUCIBLE_TEST_ASSERT(kTest, record(rig, index));
    wait_for_pipeline(bt, rig);
    auto stopped_again = std::move(running).stop();

    CRUCIBLE_TEST_ASSERT(kTest, regions_before_gap > 0 && "the loop before the gap published no region");
    CRUCIBLE_TEST_ASSERT(kTest, bt.uncompiled_regions().total() > regions_before_gap
                                    && "the loop after the gap published no region");
    // A slot of the queue is state of the publish stage, so the read runs in
    // a job.
    uint32_t foreign_regions = 0;
    stopped_again.run_on_publish_stage([&foreign_regions](BackgroundThread::PublishStageView& view,
                                                          BackgroundThread::PublishStage const& stage) noexcept {
        BackgroundThread::UncompiledRegions const& queue = view.uncompiled_regions();
        for (uint32_t age = 0; age < queue.size(); ++age) {
            const bool is_one_loop = view.with_region(stage, queue.at(stage, age),
                                                      [](crucible::RegionNode const& region) noexcept {
                                                          return is_one_iteration(region.ops.view());
                                                      })
                                         .expect("the store keeps each region of the queue");
            if (!is_one_loop) ++foreign_regions;
        }
    });
    CRUCIBLE_TEST_ASSERT(kTest, foreign_regions == 0 && "a region holds ops that are not one iteration of the loop");
}

// The ops of one iteration that the ring cannot hold, each with a key of its own.
constexpr uint64_t kLongPeriod = TraceRing::CAPACITY + kRefused;

// Records one iteration of kLongPeriod ops while no pipeline runs, so the full ring
// refuses the last kRefused ops, and then runs the pipeline over the ring.
template <class Stopped>
[[nodiscard]] Stopped run_a_torn_iteration(TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
    uint64_t refused = 0;
    for (uint64_t index = 0; index < kLongPeriod; ++index) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{kSchemaBase + index};
        if (!rig.append_entry(entry, MetaIndex::none())) ++refused;
    }
    CRUCIBLE_TEST_ASSERT(kTest, refused == kRefused);
    auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    wait_for_pipeline(bt, rig);
    return std::move(running).stop();
}

// The iterations that miss the same ops record equal streams, so nothing but the gap
// between them tells that a region of one of them misses those ops.
template <class Stopped>
void check_equal_torn_iterations(TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
    auto after_one = run_a_torn_iteration(rig, bt, std::move(stopped));
    auto after_two = run_a_torn_iteration(rig, bt, std::move(after_one));
    auto after_three = run_a_torn_iteration(rig, bt, std::move(after_two));
    CRUCIBLE_TEST_ASSERT(kTest,
                         bt.uncompiled_regions().total() == 0 && "a region misses the ops that the ring refused");

    // The loop after the last gap gives regions again.
    auto running = std::move(after_three).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    for (uint64_t index = 0; index < kIterationsAfterGap * kPeriod; ++index)
        CRUCIBLE_TEST_ASSERT(kTest, record(rig, index));
    wait_for_pipeline(bt, rig);
    auto stopped_again = std::move(running).stop();
    CRUCIBLE_TEST_ASSERT(kTest, bt.uncompiled_regions().total() > 0 && "the loop after the gap published no region");
}

void test_iterations_that_miss_the_same_ops_give_no_region() {
    TraceRig rig{};
    crucible::with_background_thread(::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
                                     [&rig](BackgroundThread const& bt, auto stopped) noexcept {
                                         check_equal_torn_iterations(rig, bt, std::move(stopped));
                                     });
}

// The forward of a model with kPeriod ops.
constexpr crucible::IterationDetector::ModelNumber kCutModel{3};

// Records one forward and gives its exit, as the front end does.  No pipeline runs at the entry.
// Before a cut forward the ring gets full, so it refuses the first op of the forward.  Then the
// pipeline starts, empties the ring, and takes the other ops.
template <class Stopped>
[[nodiscard]] Stopped run_a_forward(TraceRig& rig, BackgroundThread const& bt, Stopped stopped, bool is_cut,
                                    uint64_t& lone_ops) noexcept {
    const auto record_op = [&rig](uint64_t schema) noexcept {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{schema};
        return rig.append_entry(entry, MetaIndex::none());
    };
    // Each op before the forward has a key of its own, so it is part of no iteration.
    while (is_cut && rig.has_room())
        CRUCIBLE_TEST_ASSERT(kTest, record_op(kSchemaBase + (uint64_t{1} << 32) + lone_ops++));
    bt.note_mark(crucible::IterationDetector::MarkKind::forward_entry, rig.ring_total_produced());
    CRUCIBLE_TEST_ASSERT(kTest, record_op(kSchemaBase) == !is_cut);
    auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    wait_for_pipeline(bt, rig);
    for (uint64_t op = 1; op < kPeriod; ++op)
        CRUCIBLE_TEST_ASSERT(kTest, record_op(kSchemaBase + op));
    const uint32_t taken = is_cut ? kPeriod - 1 : kPeriod;
    bt.note_exit({.length = taken, .model = kCutModel, .is_whole = !is_cut, .use = {}}, rig.ring_total_produced());
    CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
    return std::move(running).stop();
}

// Two forwards that miss the same op record equal streams, and a region of them would miss that
// op.  So they give no region.  Two whole forwards of the same model then give one.
template <class Stopped>
void check_cut_forwards(TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
    uint64_t lone_ops = 0;
    auto after_one = run_a_forward(rig, bt, std::move(stopped), true, lone_ops);
    auto after_two = run_a_forward(rig, bt, std::move(after_one), true, lone_ops);
    CRUCIBLE_TEST_ASSERT(kTest, bt.uncompiled_regions().total() == 0 && "a region misses the op that the ring refused");
    auto after_three = run_a_forward(rig, bt, std::move(after_two), false, lone_ops);
    static_cast<void>(run_a_forward(rig, bt, std::move(after_three), false, lone_ops));
    CRUCIBLE_TEST_ASSERT(kTest, bt.uncompiled_regions().total() == 1 && "two whole forwards gave no region");
}

void test_forwards_that_a_full_ring_cut_give_no_region() {
    TraceRig rig{};
    crucible::with_background_thread(
        ::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
        [&rig](BackgroundThread const& bt, auto stopped) noexcept { check_cut_forwards(rig, bt, std::move(stopped)); });
}

// Records an op with a tail of one scalar.  Returns false when the tail ring refused it.
[[nodiscard]] bool record_tailed(TraceRig& rig, uint64_t schema) {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{schema};
    crucible::ScalarTail tail{};
    CRUCIBLE_TEST_ASSERT(kTest, tail.try_append(17, 5, crucible::ScalarType2::INT));
    const ::fixy::FixedArray<crucible::TensorMeta, 1> no_records{};
    return crucible::test::with_synthetic_op(
        entry, no_records, 0,
        [&rig, &tail](crucible::ValidatedOp const& op) noexcept { return rig.record_tailed(op, tail); });
}

// Records four steps of an optimizer, each with a mark, one op with a tail and kPlainOps
// ops with no tail.  Checks that the ring takes each tailed op, or that it takes none.
constexpr uint64_t kPlainOps = 10;
void record_steps(TraceRig& rig, BackgroundThread const& bt, bool takes_tails) {
    for (uint32_t step = 0; step < 4; ++step) {
        bt.note_mark(crucible::IterationDetector::MarkKind::iteration_entry, rig.ring_total_produced());
        CRUCIBLE_TEST_ASSERT(kTest, record_tailed(rig, kSchemaBase) == takes_tails);
        for (uint64_t op = 1; op <= kPlainOps; ++op) {
            TraceRing::Entry entry{};
            entry.schema_hash = crucible::SchemaHash{kSchemaBase + op};
            CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, MetaIndex::none()));
        }
    }
}

// Fills the tail ring with the tails of the ops from position on, which the trace ring
// does not hold.  The detect stage takes a tail with the op at its position, so the ring
// stays full until those ops come, at each pace of the pipeline.
void fill_tail_ring(TraceRig& rig, uint64_t position) {
    for (uint64_t op = 0; op < crucible::MetaLog::TAIL_CAPACITY; ++op) {
        crucible::ScalarTail tail{};
        CRUCIBLE_TEST_ASSERT(kTest, tail.try_append(17, 5, crucible::ScalarType2::INT));
        tail.set_trace_position(crucible::TracePosition{position + op});
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_tail(tail));
    }
}

// The full tail ring refuses the one tailed op of each of four steps, and the trace ring
// takes the plain ops after it.  No pipeline runs in that time, so the stage reads the
// four gaps inside one batch.
template <class Stopped>
void check_gaps_inside_a_batch(TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
    fill_tail_ring(rig, 4 * kPlainOps);
    record_steps(rig, bt, false);
    auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    wait_for_pipeline(bt, rig);
    CRUCIBLE_TEST_ASSERT(kTest, bt.uncompiled_regions().total() == 0 && "a region misses the op of each step");

    // The ops of the tails take them out of the ring, so the next steps are whole.
    for (uint64_t op = 0; op < crucible::MetaLog::TAIL_CAPACITY; ++op) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{kSchemaBase + 0x1000 + op};
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, MetaIndex::none()));
        if (op % 4096 == 4095) wait_for_pipeline(bt, rig);
    }
    record_steps(rig, bt, true);
    wait_for_pipeline(bt, rig);
    static_cast<void>(std::move(running).stop());
    CRUCIBLE_TEST_ASSERT(kTest, bt.uncompiled_regions().total() > 0 && "whole steps gave no region");
}

// The full tail ring refuses an op of an open forward while the trace ring holds no op.
// The detect stage holds the ops before the gap, and the log holds their records.  The
// ask brings the gap to the stage with no later op, and the log gets the records back.
// The drain takes no deadline, so no clock brings the gap there.
template <class Stopped>
void check_an_ask_at_a_gap(TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
    constexpr uint64_t kOps = 9 * kPeriod;
    stopped.fix_drain_budget(kTest, ::foundation::os::WaitBudget::zero());
    auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    bt.note_mark(crucible::IterationDetector::MarkKind::forward_entry, 0);
    for (uint64_t index = 0; index < kOps; ++index) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{kSchemaBase + index};
        entry.num_outputs = 1;
        const ::fixy::FixedArray<crucible::TensorMeta, 1> record{};
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, rig.append_metas(record.view())));
    }
    CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, rig.log_total_produced() == MetaIndex{kOps});
    CRUCIBLE_TEST_ASSERT(kTest, rig.log_total_released() == MetaIndex{0} && "the log lost a record of an open forward");

    fill_tail_ring(rig, 2 * kOps);
    CRUCIBLE_TEST_ASSERT(kTest, !record_tailed(rig, kSchemaBase));
    bt.ask_drain_for_producer();
    const auto pause = ::fixy::time::mint_bounded_sleep<kPollNanos>(kTest);
    while (rig.log_total_released() != rig.log_total_produced())
        (void)pause.sleep_for(kPollNanos);
    static_cast<void>(std::move(running).stop());
}

void test_an_ask_at_a_gap_frees_the_records() {
    TraceRig rig{};
    crucible::with_background_thread(::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
                                     [&rig](BackgroundThread const& bt, auto stopped) noexcept {
                                         check_an_ask_at_a_gap(rig, bt, std::move(stopped));
                                     });
}

void test_gaps_inside_a_batch_give_no_region() {
    TraceRig rig{};
    crucible::with_background_thread(::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
                                     [&rig](BackgroundThread const& bt, auto stopped) noexcept {
                                         check_gaps_inside_a_batch(rig, bt, std::move(stopped));
                                     });
}

void test_refused_ops_give_no_wrong_region() {
    TraceRig rig{};
    crucible::with_background_thread(
        ::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
        [&rig](BackgroundThread const& bt, auto stopped) noexcept { check_refused_ops(rig, bt, std::move(stopped)); });
}

}  // namespace

int main() {
    test_refused_ops_give_no_wrong_region();
    test_iterations_that_miss_the_same_ops_give_no_region();
    test_forwards_that_a_full_ring_cut_give_no_region();
    test_gaps_inside_a_batch_give_no_region();
    test_an_ask_at_a_gap_frees_the_records();
    return 0;
}
