// A Vigil that permits no pause leaves out whole iterations while its buffers have no room for one
// (Vigil::can_hold_ops).
//
//   - In a child of a fork no stage takes an op, so the buffers fill at the same op on each host.  The
//     recording takes the iterations that fit, and it leaves out each one after them.  No buffer refuses an
//     op, for the marks of a forward and for the marks of a step.
//   - A program with a running pipeline loses no op at any speed.  Each pair of equal forwards that the
//     recording took gives an iteration.
//   - An iteration that is larger than a buffer never fits.  The recording takes it while the pipeline keeps
//     pace with the program.
//   - A Vigil that permits a pause leaves nothing out.

#include <crucible/IterationDetector.h>
#include <crucible/MetaLog.h>
#include <crucible/RecordPauses.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Effect.h>

#include "test_harness.h"
#include "vigil_harness.h"

#include <cstdint>
#include <utility>

namespace {

namespace fp = ::fixy::process;
using crucible::ForwardExit;
using crucible::IterationDetector;
using crucible::MetaLog;
using crucible::RecordPauses;
using crucible::TraceRing;
using crucible::Vigil;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr fp::WaitLimit kLimit{std::uint32_t{60000}};
constexpr uint32_t kIterations = 18;

// The marks of a program at the start of an iteration.
enum class Marks : uint8_t {
    forward,
    step,
};

[[nodiscard]] Vigil make_vigil(RecordPauses::Time longest_pause) {
    Vigil::Config config{};
    config.longest_pause = longest_pause;
    return crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, std::move(config));
}

// Gives some ops to the Vigil as a front end does.  The family and the place give the hash of an op.
void record_ops(Vigil& vigil, uint32_t ops, uint64_t family) {
    for (uint32_t place = 0; place < ops; ++place) {
        (void)vigil.take_entry_marks(vigil.mint_producer_context());
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{(family << 32) + 0x1000 + place};
        entry.shape_hash = crucible::ShapeHash{(family << 32) + 0x9000 + place};
        (void)crucible::test::record_synthetic(vigil, entry, ::fixy::FixedArray<crucible::TensorMeta, 1>{}, 0);
    }
}

// Runs one iteration as a front end does: a mark, and then the ops while a region can hold them.  Gives true
// when the recording took the iteration.
bool run_iteration(Vigil& vigil, Marks marks, IterationDetector::ModelNumber model, uint32_t ops, uint64_t family) {
    if (marks == Marks::forward) {
        vigil.mark_forward_entry(vigil.mint_producer_context(), model);
    } else {
        vigil.mark_iteration_entry(vigil.mint_producer_context());
    }
    bool const is_taken = vigil.can_hold_ops();
    if (is_taken) record_ops(vigil, ops, family);
    if (marks == Marks::forward) vigil.mark_forward_exit(vigil.mint_producer_context(), model, ForwardExit::returned);
    return is_taken;
}

// True when each buffer took each op.
[[nodiscard]] bool has_lost_nothing(Vigil const& vigil) {
    Vigil::MetaLogFigures const figures = vigil.meta_log_figures();
    return vigil.ring_drops() == 0 && figures.refused_ops == 0 && figures.refused_tails == 0;
}

// The program of an attached model also gives some ops after each forward.  They find room in the ring, and the
// size of a forward that stays out is not the count of them.
void test_a_stopped_pipeline_gets_whole_iterations(Marks marks, uint32_t ops_after_each) {
    constexpr uint32_t kOps = 10000;
    constexpr uint32_t kFit = TraceRing::CAPACITY / kOps;
    static_assert(kFit > 2 && kFit < kIterations);
    CRUCIBLE_TEST_ASSERT(kTest, kIterations * ops_after_each < TraceRing::CAPACITY - kFit * kOps);
    Vigil vigil = make_vigil(RecordPauses::Time{0});
    auto const run = [&vigil, marks, ops_after_each]() noexcept {
        for (uint32_t iteration = 0; iteration < kIterations; ++iteration) {
            bool const is_taken = run_iteration(vigil, marks, IterationDetector::ModelNumber{1}, kOps, 1);
            if (marks == Marks::forward) CRUCIBLE_TEST_ASSERT(kTest, vigil.has_forward_with_refused_ops() == !is_taken);
            record_ops(vigil, ops_after_each, 2);
            CRUCIBLE_TEST_ASSERT(kTest, has_lost_nothing(vigil) && "a buffer refused an op of an iteration");
            CRUCIBLE_TEST_ASSERT(kTest, is_taken == (iteration < kFit));
        }
        // A front end whose gate is open gives an op in the iteration that stays out.  The Vigil takes none, and
        // the mark of the step waits on.  A forward that stays out ended at its exit.
        CRUCIBLE_TEST_ASSERT(kTest, vigil.is_left_out() == (marks == Marks::step));
        for (uint32_t op = 0; vigil.is_left_out() && op < 3; ++op)
            CRUCIBLE_TEST_ASSERT(kTest, vigil.take_entry_marks(vigil.mint_producer_context()).is_none());
        CRUCIBLE_TEST_ASSERT(kTest, vigil.ring_total_produced()
                                        == uint64_t{kFit} * kOps + uint64_t{kIterations} * ops_after_each);
        CRUCIBLE_TEST_ASSERT(kTest, vigil.record_pauses().left_out == kIterations - kFit);
        CRUCIBLE_TEST_ASSERT(kTest, vigil.record_pauses().count == 0);
    };
    fp::ChildReport const report =
        fp::wait_within(fp::spawn_child(kTest, run).expect("the test starts a child"), kLimit)
            .expect("the test waits for its child");
    if (!report.is_exit_with(0)) ::fixy::report(::fixy::Sink::Err, "the child wrote:\n{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(kTest, !report.is_ended_at_limit() && report.is_exit_with(0));
    ::fixy::check::pass(kTest, "  test_a_stopped_pipeline_gets_whole_iterations: PASSED\n");
}

// Each model has two equal forwards, so the second one is an iteration when the recording took both.  No
// region of the model comes before the next model, so the Vigil records each forward.
void test_a_fast_program_loses_no_op() {
    constexpr uint32_t kOps = 20000;
    Vigil vigil = make_vigil(RecordPauses::Time{0});
    uint32_t whole_pairs = 0;
    for (uint8_t pair = 1; pair <= kIterations; ++pair) {
        IterationDetector::ModelNumber const model{pair};
        bool const is_first = run_iteration(vigil, Marks::forward, model, kOps, pair);
        bool const is_second = run_iteration(vigil, Marks::forward, model, kOps, pair);
        whole_pairs += is_first && is_second ? 1 : 0;
        CRUCIBLE_TEST_ASSERT(kTest, has_lost_nothing(vigil) && "a buffer refused an op of an iteration");
    }
    CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
    // The last exit has no op after it, so the detect stage can take it after the flush.
    while (vigil.bg_iterations_completed() != whole_pairs)
        CRUCIBLE_SPIN_PAUSE;
    ::fixy::check::pass(kTest, "  test_a_fast_program_loses_no_op: PASSED ({} of {} pairs, {} forwards left out)\n",
                        whole_pairs, kIterations, vigil.record_pauses().left_out);
}

void test_an_idle_pipeline_takes_a_large_iteration() {
    constexpr uint32_t kOps = TraceRing::CAPACITY + 4096;
    Vigil vigil = make_vigil(RecordPauses::Time{0});
    for (uint32_t iteration = 0; iteration < 3; ++iteration) {
        CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, run_iteration(vigil, Marks::step, {}, kOps, 1)
                                        && "an iteration that is larger than the ring stays out for ever");
    }
    CRUCIBLE_TEST_ASSERT(kTest, vigil.record_pauses().left_out == 0);
    ::fixy::check::pass(kTest, "  test_an_idle_pipeline_takes_a_large_iteration: PASSED\n");
}

// The detect stage cuts the first iteration at an op after the third mark.  At that mark the log holds two
// iterations, and it has no room for one more, but the pipeline is idle.  Only the next ops bring the cut.  So
// the recording must take the iteration, or no later one ever comes in.
void test_an_idle_pipeline_with_a_full_log_takes_the_iteration() {
    // Two iterations leave less than one iteration of room in the smallest log.
    constexpr uint32_t kOps = MetaLog::MIN_CAPACITY / crucible::kMaxOpRecords * 35 / 100;
    constexpr uint64_t kRecords = uint64_t{kOps} * crucible::kMaxOpRecords;
    static_assert(2 * kRecords <= MetaLog::MIN_CAPACITY && 3 * kRecords > MetaLog::MIN_CAPACITY);
    Vigil::Config config{};
    config.longest_pause = RecordPauses::Time{0};
    config.meta_log_budget = ::fixy::ByteCount{MetaLog::MIN_CAPACITY * sizeof(crucible::TensorMeta)};
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, std::move(config));
    ::fixy::FixedArray<crucible::TensorMeta, crucible::kMaxOpRecords> const records{};
    for (uint32_t iteration = 0; iteration < 8; ++iteration) {
        CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
        vigil.mark_iteration_entry(vigil.mint_producer_context());
        CRUCIBLE_TEST_ASSERT(kTest, vigil.can_hold_ops() && "an idle pipeline gets no op, so it never goes on");
        for (uint32_t place = 0; place < kOps; ++place) {
            (void)vigil.take_entry_marks(vigil.mint_producer_context());
            TraceRing::Entry entry{};
            entry.schema_hash = crucible::SchemaHash{0x1000 + place};
            entry.shape_hash = crucible::ShapeHash{0x9000 + place};
            entry.num_inputs = crucible::kMaxOpInputs;
            entry.num_outputs = crucible::kMaxOpOutputs;
            (void)crucible::test::record_synthetic(vigil, entry, records, crucible::kMaxOpRecords);
            // The first ops bring the cut, and the flush waits for the room that it gives.
            if (place == 2 * IterationDetector::K) CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
        }
        CRUCIBLE_TEST_ASSERT(kTest, has_lost_nothing(vigil));
    }
    CRUCIBLE_TEST_ASSERT(kTest, vigil.record_pauses().left_out == 0);
    ::fixy::check::pass(kTest, "  test_an_idle_pipeline_with_a_full_log_takes_the_iteration: PASSED\n");
}

void test_a_vigil_that_can_pause_leaves_nothing_out() {
    constexpr uint32_t kOps = 20000;
    Vigil vigil = make_vigil(RecordPauses::kPresetLongest);
    for (uint32_t iteration = 0; iteration < kIterations; ++iteration)
        CRUCIBLE_TEST_ASSERT(kTest, run_iteration(vigil, Marks::step, {}, kOps, iteration));
    CRUCIBLE_TEST_ASSERT(kTest, has_lost_nothing(vigil) && vigil.record_pauses().left_out == 0);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.ring_total_produced() == uint64_t{kIterations} * kOps);
    ::fixy::check::pass(kTest, "  test_a_vigil_that_can_pause_leaves_nothing_out: PASSED\n");
}

}  // namespace

int main() {
    test_a_stopped_pipeline_gets_whole_iterations(Marks::forward, 0);
    test_a_stopped_pipeline_gets_whole_iterations(Marks::forward, 8);
    test_a_stopped_pipeline_gets_whole_iterations(Marks::step, 0);
    test_a_fast_program_loses_no_op();
    test_an_idle_pipeline_takes_a_large_iteration();
    test_an_idle_pipeline_with_a_full_log_takes_the_iteration();
    test_a_vigil_that_can_pause_leaves_nothing_out();
    ::fixy::check::pass(kTest, "test_vigil_left_out_iterations: all tests passed\n");
    return 0;
}
