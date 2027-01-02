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
//   - The recording can take one part of a step and leave the other one out, and no region holds the part.  So an
//     evaluation with no step marks comes in after a step that stays out.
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
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>

#include "test_harness.h"
#include "test_part.h"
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

// A wait for a stage sleeps, so it costs no instructions, also on a host where the stage gets little time.
void pause_a_moment() noexcept {
    constexpr uint64_t kPollNanos = 100000;
    static_cast<void>(::fixy::time::mint_bounded_sleep<kPollNanos>(kTest).sleep_for(kPollNanos));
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

// A Vigil that permits no pause, with a log for MetaLog::MIN_CAPACITY records.
[[nodiscard]] Vigil make_vigil_with_the_smallest_log() {
    Vigil::Config config{};
    config.longest_pause = RecordPauses::Time{0};
    config.meta_log_budget = ::fixy::ByteCount{MetaLog::MIN_CAPACITY * sizeof(crucible::TensorMeta)};
    return crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, std::move(config));
}

// Gives the ops of a family from the place first up to end, each with the most records of an op.
void record_full_ops(Vigil& vigil, uint32_t first, uint32_t end, uint64_t family) {
    ::fixy::FixedArray<crucible::TensorMeta, crucible::kMostLiveRecords> const records{};
    for (uint32_t place = first; place < end; ++place) {
        (void)vigil.take_entry_marks(vigil.mint_producer_context());
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{(family << 32) + 0x1000 + place};
        entry.shape_hash = crucible::ShapeHash{(family << 32) + 0x9000 + place};
        entry.num_inputs = crucible::kMostLiveRecords / 2;
        entry.num_outputs = crucible::kMostLiveRecords / 2;
        (void)crucible::test::record_synthetic(vigil, entry, records, crucible::kMostLiveRecords);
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
    CRUCIBLE_TEST_ASSERT(kTest, vigil.bg_iterations_completed() == whole_pairs);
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
    constexpr uint32_t kOps = MetaLog::MIN_CAPACITY / crucible::kMostLiveRecords * 35 / 100;
    constexpr uint64_t kRecords = uint64_t{kOps} * crucible::kMostLiveRecords;
    static_assert(2 * kRecords <= MetaLog::MIN_CAPACITY && 3 * kRecords > MetaLog::MIN_CAPACITY);
    // The first ops of an iteration bring the cut, and a flush waits for the room that it gives.
    constexpr uint32_t kOpsOfTheCut = 2 * IterationDetector::K + 1;
    Vigil vigil = make_vigil_with_the_smallest_log();
    for (uint32_t iteration = 0; iteration < 8; ++iteration) {
        CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
        vigil.mark_iteration_entry(vigil.mint_producer_context());
        CRUCIBLE_TEST_ASSERT(kTest, vigil.can_hold_ops() && "an idle pipeline gets no op, so it never goes on");
        record_full_ops(vigil, 0, kOpsOfTheCut, 1);
        CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
        record_full_ops(vigil, kOpsOfTheCut, kOps, 1);
        CRUCIBLE_TEST_ASSERT(kTest, has_lost_nothing(vigil));
    }
    CRUCIBLE_TEST_ASSERT(kTest, vigil.record_pauses().left_out == 0);
    ::fixy::check::pass(kTest, "  test_an_idle_pipeline_with_a_full_log_takes_the_iteration: PASSED\n");
}

// The part of the second step of a turn that the ring holds.
enum class PartInRing : uint8_t {
    last_forward,
    first_forwards,
};

// A loop with two steps in each turn, as the one of two networks: one step has one forward, and the next one
// has three.  The third forward is one more than the step before had, so the recording decides again at its
// entry.  After some turns the stages are behind, and a step right before a decision fills the ring.  A wait
// before the decision gives the room back.  So the recording leaves the second step out at its mark and takes
// its last forward, or it takes the step and leaves out its last forward.  Each region holds the ops of whole
// steps all the same: of one step, or of one turn.
void test_no_region_holds_a_part_of_a_step(PartInRing part) {
    constexpr uint32_t kOpsOfTheLast = 3000;
    constexpr uint32_t kMostTurns = 30;
    constexpr uint32_t kParts = 8;
    bool const has_last = part == PartInRing::last_forward;
    uint32_t const ops_of_the_first = has_last ? 60000 : 5000;
    uint32_t const ops_of_a_forward = has_last ? 20000 : 30000;
    uint32_t const ops_of_the_second = 2 * ops_of_a_forward + kOpsOfTheLast;
    Vigil vigil = make_vigil(RecordPauses::Time{0});
    auto const wait_for_room = [&vigil]() noexcept {
        while (vigil.ring_size().peek() > TraceRing::CAPACITY / 16)
            pause_a_moment();
    };
    auto const check_newest_region = [&vigil, ops_of_the_first, ops_of_the_second]() noexcept {
        uint32_t const ops =
            vigil
                .with_active_region(vigil.mint_producer_context(),
                                    [](crucible::RegionNode const& region) noexcept { return region.num_ops(); })
                .value_or(0);
        bool const is_whole = ops == 0 || ops == ops_of_the_first || ops == ops_of_the_second
                           || ops == ops_of_the_first + ops_of_the_second;
        if (!is_whole) ::fixy::report(::fixy::Sink::Err, "a region holds {} ops\n", ops);
        CRUCIBLE_TEST_ASSERT(kTest, is_whole && "a region holds a part of a step");
    };
    uint32_t parts = 0;
    for (uint32_t turn = 0; turn < kMostTurns && parts < kParts; ++turn) {
        wait_for_room();
        vigil.mark_iteration_entry(vigil.mint_producer_context());
        static_cast<void>(run_iteration(vigil, Marks::forward, IterationDetector::ModelNumber{1}, ops_of_the_first, 1));
        if (!has_last) wait_for_room();
        vigil.mark_iteration_entry(vigil.mint_producer_context());
        bool const is_start_in = vigil.can_hold_ops();
        static_cast<void>(run_iteration(vigil, Marks::forward, IterationDetector::ModelNumber{2}, ops_of_a_forward, 2));
        static_cast<void>(run_iteration(vigil, Marks::forward, IterationDetector::ModelNumber{3}, ops_of_a_forward, 3));
        if (has_last) wait_for_room();
        bool const is_last_in =
            run_iteration(vigil, Marks::forward, IterationDetector::ModelNumber{4}, kOpsOfTheLast, 4);
        parts += is_last_in == has_last && is_start_in != has_last ? 1 : 0;
        check_newest_region();
    }
    CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
    check_newest_region();
    ::fixy::check::pass(kTest, "  test_no_region_holds_a_part_of_a_step: PASSED ({} steps with one part in the ring)\n",
                        parts);
}

// The last step of a training stays out, and an evaluation with no step marks follows.  No mark comes that could
// end the step, so its forwards must come in again by themselves, each one whole.
//
// The detect stage holds the records of the first two steps up to an op of the third one, and they leave no room for
// it in the smallest log.  So the third step stays out at any speed of the stages, unless they are through with the
// last op before the mark comes.  A host that takes the CPU from the program there gives them that time, and then
// the test starts again.
void test_an_evaluation_after_a_step_that_stays_out_comes_in() {
    constexpr uint32_t kOpsOfTheLog = MetaLog::MIN_CAPACITY / crucible::kMostLiveRecords;
    constexpr uint32_t kOpsOfTheFirst = kOpsOfTheLog * 60 / 100;
    constexpr uint32_t kOpsOfTheSecond = kOpsOfTheLog * 33 / 100;
    static_assert(kOpsOfTheFirst + 2 * kOpsOfTheSecond > kOpsOfTheLog);
    constexpr uint32_t kOpsOfTheEvaluation = 500;
    constexpr uint32_t kMostStarts = 20;
    uint32_t starts = 0;
    for (bool is_out = false; !is_out; ++starts) {
        CRUCIBLE_TEST_ASSERT(kTest, starts < kMostStarts && "the stages are through with each step at once");
        Vigil vigil = make_vigil_with_the_smallest_log();
        vigil.mark_iteration_entry(vigil.mint_producer_context());
        record_full_ops(vigil, 0, kOpsOfTheFirst, 1);
        vigil.mark_iteration_entry(vigil.mint_producer_context());
        record_full_ops(vigil, 0, kOpsOfTheSecond, 2);
        vigil.mark_iteration_entry(vigil.mint_producer_context());
        is_out = vigil.is_left_out();
        CRUCIBLE_TEST_ASSERT(kTest, has_lost_nothing(vigil));
        if (!is_out) continue;
        CRUCIBLE_TEST_ASSERT(
            kTest, !run_iteration(vigil, Marks::forward, IterationDetector::ModelNumber{1}, kOpsOfTheEvaluation, 3));
        CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
        uint32_t forwards_in = 0;
        for (uint32_t forward = 0; forward < 8; ++forward) {
            bool const is_in =
                run_iteration(vigil, Marks::forward, IterationDetector::ModelNumber{2}, kOpsOfTheEvaluation, 4);
            forwards_in += is_in ? 1 : 0;
            CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok() && has_lost_nothing(vigil));
        }
        CRUCIBLE_TEST_ASSERT(kTest, forwards_in >= 6 && "the evaluation stays out");
    }
    ::fixy::check::pass(
        kTest, "  test_an_evaluation_after_a_step_that_stays_out_comes_in: PASSED (the start {} leaves it out)\n",
        starts);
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
    crucible::test::TestPart part{};
    if (part.runs("other_cases")) {
        test_a_stopped_pipeline_gets_whole_iterations(Marks::forward, 0);
        test_a_stopped_pipeline_gets_whole_iterations(Marks::forward, 8);
        test_a_stopped_pipeline_gets_whole_iterations(Marks::step, 0);
        test_a_fast_program_loses_no_op();
        test_an_idle_pipeline_takes_a_large_iteration();
        test_an_idle_pipeline_with_a_full_log_takes_the_iteration();
        test_a_vigil_that_can_pause_leaves_nothing_out();
        test_an_evaluation_after_a_step_that_stays_out_comes_in();
    }
    if (part.runs("last_forward")) test_no_region_holds_a_part_of_a_step(PartInRing::last_forward);
    if (part.runs("first_forwards")) test_no_region_holds_a_part_of_a_step(PartInRing::first_forwards);
    part.expect_some();
    ::fixy::check::pass(kTest, "test_vigil_left_out_iterations: all tests passed\n");
    return 0;
}
