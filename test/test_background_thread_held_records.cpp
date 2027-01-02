// The records of the metadata log that the detect stage holds.
//
// The detect stage holds each op that a later iteration can still take, and the log
// keeps the records of these ops.  The stage lets go of ops before their records fill
// the log.  So a program always finds room for its next op when the pipeline is through
// with each op before it.
//
// Each program here records on one thread.  When an append finds no room, the program lets the
// pipeline finish each op before it (BackgroundThread::flush), and then the append must find
// room.  So a second refusal is a fact of the ops alone, and not of the speed of a thread.

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MetaLog.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

using crucible::BackgroundThread;
using crucible::IterationDetector;
using crucible::MetaIndex;
using crucible::MetaLog;
using crucible::TensorMeta;
using crucible::TraceRing;
using crucible::test::TraceRig;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The records of one op.
struct Program final {
    uint16_t inputs = 0;
    uint16_t outputs = 0;
};

// The largest op, so a small count of ops fills the log.
constexpr Program kLargeOps{.inputs = crucible::kStackRecords / 2, .outputs = crucible::kStackRecords / 2};
// An op of a usual size, for a log of the default size.
constexpr Program kUsualOps{.inputs = 3, .outputs = 1};

// The smallest log.
constexpr ::fixy::ByteCount kSmallBudget{MetaLog::MIN_CAPACITY * sizeof(TensorMeta)};
constexpr uint32_t kOpsOfSmallLog = MetaLog::MIN_CAPACITY / crucible::kStackRecords;

using MostRecords = ::fixy::FixedArray<TensorMeta, crucible::kStackRecords>;

// Records of one shape with no data address, so an op gets no slot of a plan.
[[nodiscard]] MostRecords make_records() noexcept {
    const ::fixy::FixedArray<crucible::TensorDim, 1> sizes{crucible::tensor_dim(4)};
    TensorMeta meta{};
    meta.set_shape(crucible::contiguous_tensor_shape(crucible::TensorSizes{sizes.view()}).expect("a shape of rank 1"));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.layout = crucible::Layout::Strided;
    MostRecords records{};
    for (const auto place : records.indices())
        records.set(place, meta);
    return records;
}

// The thread that records.  Each append must find room at once, or after a flush.
class Recorder {
public:
    Recorder(Program program, ::fixy::Ref<TraceRig> rig, ::fixy::Ref<BackgroundThread const> bt) noexcept
        : program_{program}, rig_{rig}, bt_{bt} {}

    void mark_iteration() noexcept {
        bt_->note_mark(IterationDetector::MarkKind::iteration_entry, rig_->ring_total_produced());
    }

    // Records the ops from first on.  Two runs from one first op hold the same ops.
    void run_ops(uint64_t first, uint32_t ops) noexcept {
        const ::fixy::View<const TensorMeta> records =
            records_.view()
                .window(0, uint32_t{program_.inputs} + uint32_t{program_.outputs})
                .expect("an op holds at most kStackRecords");
        for (uint32_t op = 0; op < ops; ++op) {
            MetaIndex start = rig_->append_metas(records);
            if (!start.is_valid() || !rig_->has_room()) flush();
            if (!start.is_valid()) start = rig_->append_metas(records);
            CRUCIBLE_TEST_ASSERT(kTest, start.is_valid() && "the log had no room, and the pipeline had no open op");
            TraceRing::Entry entry{};
            entry.schema_hash = crucible::SchemaHash{0x100000 + first + op};
            entry.shape_hash = crucible::ShapeHash{0x470};
            entry.num_inputs = program_.inputs;
            entry.num_outputs = program_.outputs;
            CRUCIBLE_TEST_ASSERT(kTest, rig_->append_entry(entry, start));
        }
    }

    // Records one op with the most records of an op.  The log must have room for them at once.
    void run_widest_op() noexcept {
        const TensorMeta record = *records_.view().get(0).expect("the list holds a record");
        const ::fixy::HeapArray<TensorMeta> records =
            ::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<TensorMeta>::constant<crucible::kMaxOpRecords>(), record);
        const MetaIndex start = rig_->append_metas(records.view());
        CRUCIBLE_TEST_ASSERT(kTest, start.is_valid() && "the stage held the records up to the room of the widest op");
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x900000};
        entry.shape_hash = crucible::ShapeHash{0x470};
        entry.num_inputs = crucible::kMaxOpInputs;
        entry.num_outputs = crucible::kMaxOpOutputs;
        CRUCIBLE_TEST_ASSERT(kTest, rig_->append_entry(entry, start));
    }

    // An iteration of a training loop, with its mark.
    void run_iteration(uint64_t first, uint32_t ops) noexcept {
        mark_iteration();
        run_ops(first, ops);
    }

    // The first ops of a next iteration, which end the one before it.
    void end_last_iteration(uint64_t first) noexcept {
        run_iteration(first, IterationDetector::K);
        flush();
    }

    void flush() noexcept { CRUCIBLE_TEST_ASSERT(kTest, bt_->flush(kTest).is_ok()); }

private:
    Program program_;
    ::fixy::Ref<TraceRig> rig_;
    ::fixy::Ref<BackgroundThread const> bt_;
    MostRecords records_ = make_records();
};

// Runs body with the recorder of a started pipeline.
template <class Body>
void run_pipeline(Program program, ::fixy::ByteCount log_budget, Body const& body) {
    TraceRig rig{MetaIndex{0}, log_budget};
    crucible::with_background_thread(
        kAlloc, rig.ring_side(), rig.log_side(), {},
        [&rig, &body, program](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
            Recorder recorder{program, ::fixy::erase_brand(::fixy::to(rig)), ::fixy::erase_brand(::fixy::to(bt))};
            body(recorder, bt);
            static_cast<void>(std::move(running).stop());
        });
}

// A mark at the first op, and then more ops than an iteration can hold.  The detector keeps
// the mark, so the stage holds the newest MAX_HELD_OPS ops for it.  With four records each,
// these ops have eight records more than the log.
void test_a_long_stretch_leaves_room_for_the_next_op() {
    constexpr uint32_t kOps = IterationDetector::MAX_HELD_OPS + 4;
    static_assert(uint64_t{IterationDetector::MAX_HELD_OPS} * 4 > MetaLog::DEFAULT_CAPACITY);
    run_pipeline(kUsualOps, MetaLog::DEFAULT_BUDGET, [](Recorder& recorder, BackgroundThread const& bt) noexcept {
        recorder.run_iteration(0, kOps);
        recorder.flush();
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 0);
    });
    ::fixy::check::pass(kTest, "  test_a_long_stretch_leaves_room_for_the_next_op: PASSED\n");
}

// Ops of one iteration that leave half of the room of the widest op in the log.  The stage
// lets go of some of them, so the widest op finds its room with no other op before it.
void test_a_long_stretch_leaves_room_for_the_widest_op() {
    constexpr uint32_t kOps = (MetaLog::MIN_CAPACITY - crucible::kMaxOpRecords / 2) / crucible::kStackRecords;
    run_pipeline(kLargeOps, kSmallBudget, [](Recorder& recorder, BackgroundThread const& /*bt*/) noexcept {
        recorder.run_iteration(0, kOps);
        recorder.flush();
        recorder.run_widest_op();
        recorder.flush();
    });
    ::fixy::check::pass(kTest, "  test_a_long_stretch_leaves_room_for_the_widest_op: PASSED\n");
}

// Two equal iterations fit in the log one at a time, and not together.  The stage lets go of
// the first one at the mark of the second one, so the second one gives its region.
void test_a_full_log_keeps_the_newest_iteration() {
    constexpr uint32_t kOps = kOpsOfSmallLog * 6 / 10;
    run_pipeline(kLargeOps, kSmallBudget, [](Recorder& recorder, BackgroundThread const& bt) noexcept {
        recorder.run_iteration(0, kOps);
        recorder.run_iteration(0, kOps);
        recorder.end_last_iteration(0);
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 1);
        CRUCIBLE_TEST_ASSERT(kTest, bt.boundary_sources.past_the_log() == 0);
    });
    ::fixy::check::pass(kTest, "  test_a_full_log_keeps_the_newest_iteration: PASSED\n");
}

// A stream with no mark.  The stage holds the older half of the history too, which is dead
// here, and it lets go of that half and not of the last iteration.
void test_a_stream_with_no_mark_keeps_its_last_iteration() {
    constexpr uint32_t kOps = kOpsOfSmallLog * 6 / 10;
    constexpr uint32_t kOpsBefore = kOpsOfSmallLog * 14 / 10;
    run_pipeline(kLargeOps, kSmallBudget, [](Recorder& recorder, BackgroundThread const& bt) noexcept {
        recorder.run_ops(0x100000, kOpsBefore);
        recorder.run_ops(0, kOps);
        recorder.run_ops(0, kOps);
        recorder.run_ops(0, IterationDetector::K);
        recorder.flush();
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 1);
        CRUCIBLE_TEST_ASSERT(kTest, bt.boundary_sources.past_the_log() == 0);
    });
    ::fixy::check::pass(kTest, "  test_a_stream_with_no_mark_keeps_its_last_iteration: PASSED\n");
}

// A stream with no mark and with some other ops before its loop.  The drop of the older half goes into
// the first iteration, which then gives no region.  But the log can hold an iteration, so none
// counts as past the log, and a later one gives the region.
void test_a_cut_in_the_first_iteration_is_no_iteration_past_the_log() {
    constexpr uint32_t kOps = kOpsOfSmallLog * 73 / 100;
    constexpr uint32_t kOpsBefore = kOpsOfSmallLog * 61 / 100;
    run_pipeline(kLargeOps, kSmallBudget, [](Recorder& recorder, BackgroundThread const& bt) noexcept {
        recorder.run_ops(0x100000, kOpsBefore);
        for (uint32_t iteration = 0; iteration < 4; ++iteration)
            recorder.run_ops(0, kOps);
        recorder.run_ops(0, IterationDetector::K);
        recorder.flush();
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() + bt.works_repeated() < bt.iterations_completed.get()
                                        && "the drop left the first iteration whole, so the test shows nothing");
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() > 0);
        CRUCIBLE_TEST_ASSERT(kTest, bt.boundary_sources.past_the_log() == 0);
    });
    ::fixy::check::pass(kTest, "  test_a_cut_in_the_first_iteration_is_no_iteration_past_the_log: PASSED\n");
}

// Iterations with more records than the log.  The detector reports them, and each one counts
// and gives no region, because a region of its last ops alone is no iteration.  The shorter
// iterations after them give theirs.
void test_an_iteration_past_the_log_gives_no_region() {
    constexpr uint32_t kOps = kOpsOfSmallLog * 11 / 10;
    constexpr uint32_t kShortOps = 100;
    run_pipeline(kLargeOps, kSmallBudget, [](Recorder& recorder, BackgroundThread const& bt) noexcept {
        for (uint32_t iteration = 0; iteration < 3; ++iteration)
            recorder.run_iteration(0, kOps);
        recorder.end_last_iteration(0x100000);
        CRUCIBLE_TEST_ASSERT(kTest, bt.iterations_completed.get() == 2);
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 0 && "a part of an iteration gave a region");
        CRUCIBLE_TEST_ASSERT(kTest, bt.boundary_sources.past_the_log() == 2);

        // The detector takes no mark before the next boundary of the long period, so the short
        // iterations go past it first.
        for (uint32_t ops = 0; ops < kOps + 3 * kShortOps; ops += kShortOps)
            recorder.run_iteration(0x200000, kShortOps);
        recorder.end_last_iteration(0x200000);
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() > 0);
        CRUCIBLE_TEST_ASSERT(kTest, bt.boundary_sources.past_the_log() == 2);
    });
    ::fixy::check::pass(kTest, "  test_an_iteration_past_the_log_gives_no_region: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_background_thread_held_records:\n");
    test_a_long_stretch_leaves_room_for_the_next_op();
    test_a_long_stretch_leaves_room_for_the_widest_op();
    test_a_full_log_keeps_the_newest_iteration();
    test_a_stream_with_no_mark_keeps_its_last_iteration();
    test_a_cut_in_the_first_iteration_is_no_iteration_past_the_log();
    test_an_iteration_past_the_log_gives_no_region();
    ::fixy::check::pass(kTest, "test_background_thread_held_records: all tests passed\n");
    return 0;
}
