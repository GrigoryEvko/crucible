// A stream that starts with ops that never occur again still compiles its
// loop, and the background pipeline holds a bounded trace while it searches.
//
// The foreground of the test waits for the pipeline many times.  Each wait
// sleeps between two reads of a counter of the pipeline, and it does not
// spin.  A spin runs instructions for each moment that the pipeline needs,
// so its count increases with the load of the host.  The launcher of the
// test limits the user instructions of the test.

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Process.h>
#include <fixy/os/Time.h>

#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include "trace_rig.h"
#include "vigil_harness.h"
#include <bit>
#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using crucible::BackgroundThread;
using crucible::IterationDetector;
using crucible::MetaIndex;
using crucible::MetaLog;
using crucible::TraceRing;
using crucible::Vigil;

namespace {

// The pause between two reads of a counter of the pipeline, in nanoseconds.
constexpr uint64_t kPollNanos = 100000;

// Waits until the background pipeline processed each op that the ring
// holds, as Vigil::flush does.  The foreground is the one producer of the
// ring, so the ops of the ring do not change during the wait.
void wait_for_pipeline(const Vigil& vigil) {
    const fixy::TestRunnerCtx runner{foundation::effects::testing::test()};
    const auto pause = fixy::time::mint_bounded_sleep<kPollNanos>(runner);
    while (!vigil.flush_complete())
        (void)pause.sleep_for(kPollNanos);
}

crucible::TensorMeta make_meta(uint64_t address) noexcept {
    crucible::TensorMeta meta{};
    meta.set_shape(crucible::vector_tensor_shape(crucible::tensor_dim(1024)));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.data_ptr = crucible::external_data_ptr(std::bit_cast<void*>(address));
    return meta;
}

// Records one op with one input and one output.  Returns false when the
// trace ring refused the op.
bool record(Vigil& vigil, uint64_t schema, uint64_t shape, uint64_t input_address, uint64_t output_address) {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{schema};
    entry.shape_hash = crucible::ShapeHash{shape};
    entry.num_inputs = 1;
    entry.num_outputs = 1;
    const ::fixy::FixedArray<crucible::TensorMeta, 2> metas{make_meta(input_address), make_meta(output_address)};
    return crucible::test::record_synthetic(vigil, entry, metas, 2);
}

// The records of each op of a long prefix that fills the metadata log: one
// input and five outputs.
constexpr uint16_t kWideRecords = 6;

// Records one op of the prefix with Records records.  Returns true when
// the metadata log refused the records.  The foreground is the one writer
// of the head of the log, so the head moves only in this call.
template <uint16_t Records = kWideRecords>
bool record_wide(Vigil& vigil, uint64_t schema, uint64_t shape, uint64_t address) {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{schema};
    entry.shape_hash = crucible::ShapeHash{shape};
    entry.num_inputs = 1;
    entry.num_outputs = Records - 1;
    ::fixy::FixedArray<crucible::TensorMeta, Records> metas{};
    for (auto const index : metas.indices())
        metas.set(index, make_meta(address + uint64_t{index.raw()} * 0x40));
    const uint64_t head_before = vigil.meta_log_total_produced().raw();
    (void)crucible::test::record_synthetic(vigil, entry, metas, Records);
    return vigil.meta_log_total_produced().raw() == head_before;
}

// Records the eight-op loop until it publishes a region or until 400
// iterations.  Returns the iterations of the loop that the region took, or
// zero when no region came.
uint32_t iterations_of_loop_to_region(Vigil& vigil) {
    wait_for_pipeline(vigil);
    for (uint32_t iteration = 0; iteration < 400; ++iteration) {
        const uint64_t base = 0x40000000 + uint64_t{iteration} * 0x10000;
        for (uint64_t op = 0; op < 8; ++op)
            (void)record(vigil, 0x100 + op, 0x200 + op, base + op * 0x100, base + (op + 1) * 0x100);
        wait_for_pipeline(vigil);
        if (vigil.with_active_region(vigil.mint_producer_context(), [](crucible::RegionNode const&) noexcept {})
                .is_some())
            return iteration + 1;
    }
    return 0;
}

// Records prefix_ops ops that never occur again, each with Records records.  The
// foreground waits for the pipeline after each run of 2^14 ops.
template <uint16_t Records>
void record_prefix(Vigil& vigil, uint64_t prefix_ops) {
    for (uint64_t i = 0; i < prefix_ops; ++i) {
        (void)record_wide<Records>(vigil, 0x1000000 + i, 0x2000000 + i, 0x100000 + i * 0x100);
        if ((i & 0x3fff) == 0) wait_for_pipeline(vigil);
    }
}

void test_prefix_that_never_recurs_publishes_a_region() {
    // Five ops before the loop, as an initialization records them.  The
    // region comes a few iterations after the loop starts.
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    record_prefix<2>(vigil, 5);
    const uint32_t iterations = iterations_of_loop_to_region(vigil);
    CRUCIBLE_TEST_ASSERT(kTest, iterations != 0 && "the loop after the prefix published no region");
    CRUCIBLE_TEST_ASSERT(kTest, iterations <= 8);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.bg_detector_boundaries() > 0);
    ::fixy::check::pass(kTest, "  test_prefix_that_never_recurs_publishes_a_region: PASSED\n");
}

void test_prefix_of_more_records_than_the_log_publishes_a_region() {
    // The prefix has more ops than the history of the detector and more records
    // than the log.  The commit markers of the pipeline release each record that
    // no later iteration can claim, so the log has room when the loop starts, and
    // the loop publishes its region.
    constexpr uint16_t kRecords = 2;
    constexpr uint64_t kPrefixOps = uint64_t{IterationDetector::HISTORY_MAX_CAPACITY} + 5000;
    static_assert(kPrefixOps * kRecords > MetaLog::DEFAULT_CAPACITY);
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    record_prefix<kRecords>(vigil, kPrefixOps);
    const uint32_t iterations = iterations_of_loop_to_region(vigil);
    CRUCIBLE_TEST_ASSERT(kTest, iterations != 0 && "the loop after a prefix past the log published no region");
    CRUCIBLE_TEST_ASSERT(kTest, iterations <= 8);
    ::fixy::check::pass(kTest, "  test_prefix_of_more_records_than_the_log_publishes_a_region: PASSED\n");
}

void test_prefix_that_fills_the_log_loses_no_op() {
    // The detect stage can hold about 2^18 ops of a prefix that it searches.
    // At six records for each op, those ops hold more records than the log.  So
    // the stage lets go of the older half of them, and the program waits while
    // the log has no room.  No op is lost, and the loop after the prefix
    // publishes its region.  The prefix goes through the log more than three times.
    constexpr uint64_t kLogRecords = uint64_t{1} << 18;
    constexpr uint64_t kPrefixOps = 150000;
    static_assert(kPrefixOps * kWideRecords > 3 * kLogRecords);
    Vigil::Config config{};
    config.meta_log_budget = ::fixy::ByteCount{kLogRecords * sizeof(crucible::TensorMeta)};
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, std::move(config));
    CRUCIBLE_TEST_ASSERT(kTest, vigil.meta_log_figures().capacity == kLogRecords);
    for (uint64_t i = 0; i < kPrefixOps; ++i)
        CRUCIBLE_TEST_ASSERT(kTest, !record_wide(vigil, 0x5000000 + i, 0x6000000 + i, 0x10000000 + i * 0x200)
                                        && "the log refused an op");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.ring_drops() == 0 && vigil.meta_log_figures().refused_ops == 0);
    const uint32_t iterations = iterations_of_loop_to_region(vigil);
    CRUCIBLE_TEST_ASSERT(kTest, iterations != 0 && "the loop after a full metadata log published no region");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.meta_log_size().peek() < kLogRecords / 2 && "the log stayed full after the loop");
    ::fixy::check::pass(kTest, "  test_prefix_that_fills_the_log_loses_no_op: PASSED\n");
}

// Ops that never occur again give no period.  The detect stage holds only the
// ops that a future iteration can claim: at most half of the history of the
// detector and K ops more.  The stream has more ops than the largest history, so
// the detector also forgets its first ones.
template <class Stopped>
void check_bounded_trace(crucible::test::TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
    auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    const fixy::TestRunnerCtx runner{foundation::effects::testing::test()};
    const auto pause = fixy::time::mint_bounded_sleep<kPollNanos>(runner);
    constexpr uint64_t kOps = uint64_t{IterationDetector::HISTORY_MAX_CAPACITY} + 5000;
    for (uint64_t i = 0; i < kOps; ++i) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x3000000 + i};
        entry.shape_hash = crucible::ShapeHash{0x4000000 + i};
        while (!rig.has_room())
            (void)pause.sleep_for(kPollNanos);
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, MetaIndex::none()));
    }
    const uint64_t target = rig.ring_total_produced();
    while (bt.total_processed.load_acquire() < target)
        (void)pause.sleep_for(kPollNanos);
    // The detect stage keeps its ops and its detector after the stop, and
    // the stop gives the handle that reads them.
    auto const quiescent = std::move(running).stop();
    CRUCIBLE_TEST_ASSERT(kTest, quiescent.pending_op_count()
                                    <= IterationDetector::HISTORY_MAX_CAPACITY / 2 + IterationDetector::K);
    CRUCIBLE_TEST_ASSERT(kTest, quiescent.detector_history_count() <= IterationDetector::HISTORY_MAX_CAPACITY);
}

void test_detect_stage_holds_a_bounded_trace() {
    crucible::test::TraceRig rig{};
    crucible::with_background_thread(::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
                                     [&rig](BackgroundThread const& bt, auto stopped) noexcept {
                                         check_bounded_trace(rig, bt, std::move(stopped));
                                     });
    ::fixy::check::pass(kTest, "  test_detect_stage_holds_a_bounded_trace: PASSED\n");
}

}  // namespace

namespace {

// The budget of the configuration gives the capacity of the metadata log.  A
// prefix of some capacities goes through a log of the smallest budget, and a
// loop after the prefix publishes its region.
//
// A child of a fork has no pipeline, so its log stays full.  It takes the ops up
// to its capacity, and it counts each op after them with its records.
void test_budget_gives_the_capacity_of_the_log() {
    Vigil::Config config{};
    config.meta_log_budget = ::fixy::ByteCount{MetaLog::MIN_CAPACITY * sizeof(crucible::TensorMeta)};
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, std::move(config));
    CRUCIBLE_TEST_ASSERT(kTest, vigil.meta_log_figures().capacity == MetaLog::MIN_CAPACITY);
    const auto refused_ops_of = [&vigil](uint64_t ops) noexcept {
        uint64_t refused_ops = 0;
        for (uint64_t i = 0; i < ops; ++i)
            if (record_wide(vigil, 0x7000000 + i, 0x8000000 + i, 0x20000000 + i * 0x200)) ++refused_ops;
        return refused_ops;
    };
    constexpr uint64_t kOpsOfLog = MetaLog::MIN_CAPACITY / kWideRecords;
    const auto fill_the_log = [&vigil, &refused_ops_of]() noexcept {
        constexpr uint64_t kPast = 100;
        CRUCIBLE_TEST_ASSERT(kTest, refused_ops_of(kOpsOfLog + kPast) == kPast);
        const Vigil::MetaLogFigures figures = vigil.meta_log_figures();
        CRUCIBLE_TEST_ASSERT(kTest, figures.refused_ops == kPast && figures.refused_records == kPast * kWideRecords
                                        && vigil.ring_drops() == 0);
    };
    const ::fixy::process::ChildReport report =
        ::fixy::process::wait(::fixy::process::spawn_child(kTest, fill_the_log).expect("the test starts a child"))
            .expect("the test waits for its child");
    if (!report.is_exit_with(0)) ::fixy::report(::fixy::Sink::Err, "the child wrote:\n{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));

    CRUCIBLE_TEST_ASSERT(kTest, refused_ops_of(4 * kOpsOfLog) == 0 && "a prefix lost an op");
    CRUCIBLE_TEST_ASSERT(kTest, iterations_of_loop_to_region(vigil) != 0
                                    && "the loop after a prefix past the log published no region");
    ::fixy::check::pass(kTest, "  test_budget_gives_the_capacity_of_the_log: PASSED\n");
}

}  // namespace

int main() {
    test_budget_gives_the_capacity_of_the_log();
    test_prefix_that_never_recurs_publishes_a_region();
    test_prefix_of_more_records_than_the_log_publishes_a_region();
    test_prefix_that_fills_the_log_loses_no_op();
    test_detect_stage_holds_a_bounded_trace();
    return 0;
}
