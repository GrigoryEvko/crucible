// The drain stage rests after a pop of few ops, and only a flush or a stop ends the rest.
//
// The test gives the stage a rest of one day (BackgroundThread::Stopped::fix_drain_rest), so the
// deadline of a rest never comes, and no clock decides the test.  With a wake lost, a flush or a
// stop below waits with no end.
//
//   - The stage rests after one op.  The ops after it stay in the ring, and neither they nor
//     the exit of a forward wake the stage.
//   - A flush ends the rest, and it returns when the pipeline processed each op.
//   - A stop ends the rest, and the pipeline processes the ops that came in it.
//   - The queue of the marks holds the forwards of a whole rest.
//   - A pop of many ops gets no rest.

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>

#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
using crucible::BackgroundThread;
using crucible::test::TraceRig;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr ::fixy::Quantity<::fixy::unit::Nanosecond, std::uint64_t> kOneDay{std::uint64_t{86400} * 1000000000};
constexpr std::uint64_t kPollNanos = 100000;
constexpr crucible::IterationDetector::ModelNumber kModel{3};

[[nodiscard]] eff::cap::Nondet nondet() noexcept { return eff::extract_bare_from_ctx<eff::Effect::Nondet>(kTest); }

void pause_a_moment() noexcept {
    static_cast<void>(::fixy::time::mint_bounded_sleep<kPollNanos>(kTest).sleep_for(kPollNanos));
}

// Records count ops.  Each op has a key of its own, so the detector finds no iteration.
void record(TraceRig& rig, std::uint32_t count) noexcept {
    for (std::uint32_t op = 0; op < count; ++op) {
        crucible::TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x1000 + rig.ring_total_produced()};
        entry.shape_hash = crucible::ShapeHash{0x2000 + rig.ring_total_produced()};
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, crucible::MetaIndex::none()));
    }
}

void wait_for_rest(BackgroundThread const& bt, std::uint32_t rests) noexcept {
    while (bt.drain_rests(nondet()) < rests)
        pause_a_moment();
}

void test_a_flush_and_a_stop_end_a_rest() {
    constexpr std::uint32_t kFewOps = 8;
    TraceRig rig{};
    crucible::with_background_thread(
        eff::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
        [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            stopped.fix_drain_rest(kTest, kOneDay);
            record(rig, 1);
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
            wait_for_rest(bt, 1);

            // The ops and the exit of a forward come in the rest, and they make no call of the kernel.
            std::uint32_t const wakes = rig.ring_consumer_wakes();
            bt.note_mark(crucible::IterationDetector::MarkKind::forward_entry, rig.ring_total_produced());
            record(rig, kFewOps);
            bt.note_exit({.length = kFewOps, .model = kModel, .is_whole = true, .use = {}}, rig.ring_total_produced());
            for (std::uint32_t look = 0; look < 100; ++look)
                pause_a_moment();
            CRUCIBLE_TEST_ASSERT(kTest, bt.drain_rests(nondet()) == 1 && rig.ring_consumer_wakes() == wakes);
            CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() <= 1 && "an op ended the rest");

            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == 1 + kFewOps);

            // The pop of the flush took few ops too, so the stage rests again.
            wait_for_rest(bt, 2);
            record(rig, kFewOps);
            static_cast<void>(std::move(running).stop());
            CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == 1 + 2 * kFewOps);
        });
    ::fixy::check::pass(kTest, "  test_a_flush_and_a_stop_end_a_rest: PASSED\n");
}

// A program runs many short forwards while the stage rests.  The marks of the program hold the entry
// and the exit of each one, so each forward after the first is an iteration.  The count is the most
// that a real rest can meet (MARKS_QUEUED of crucible/BackgroundThread.h).
//
// The first marks of a rest stand near, and the ones after them in the queue.  The program does this
// some times.  Between two rests it runs forwards one at a time, with a flush after each one, so the
// marks go back to the near place, and it fills more than its slots.
void test_a_rest_loses_no_forward() {
    constexpr std::uint32_t kForwards = 572;
    constexpr std::uint32_t kLoneForwards = 50;
    constexpr std::uint32_t kTurns = 3;
    constexpr std::uint32_t kOpsOfForward = 2;
    auto const run_forward = [](TraceRig& rig, BackgroundThread const& bt) noexcept {
        bt.note_mark(crucible::IterationDetector::MarkKind::forward_entry, rig.ring_total_produced());
        for (std::uint32_t op = 0; op < kOpsOfForward; ++op) {
            crucible::TraceRing::Entry entry{};
            entry.schema_hash = crucible::SchemaHash{0x9000 + std::uint64_t{op}};
            CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, crucible::MetaIndex::none()));
        }
        bt.note_exit({.length = kOpsOfForward, .model = kModel, .is_whole = true, .use = {}},
                     rig.ring_total_produced());
    };
    TraceRig rig{};
    crucible::with_background_thread(
        eff::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
        [&rig, &run_forward](BackgroundThread const& bt, auto stopped) noexcept {
            using Source = crucible::IterationDetector::BoundarySource;
            stopped.fix_drain_rest(kTest, kOneDay);
            record(rig, 1);
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
            std::uint32_t forwards = 0;
            for (std::uint32_t turn = 0; turn < kTurns; ++turn) {
                // A flush takes few ops here, so a rest follows it.
                std::uint32_t const rests = bt.drain_rests(nondet());
                if (turn == 0) wait_for_rest(bt, 1);
                for (std::uint32_t forward = 0; forward < kForwards; ++forward)
                    run_forward(rig, bt);
                forwards += kForwards;
                CRUCIBLE_TEST_ASSERT(kTest, bt.drain_rests(nondet()) <= rests + 1 && bt.flush(kTest).is_ok());
                CRUCIBLE_TEST_ASSERT(kTest, bt.boundary_sources.of(Source::forward_mark) == forwards - 1);
                for (std::uint32_t forward = 0; forward < kLoneForwards; ++forward) {
                    run_forward(rig, bt);
                    CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                }
                forwards += kLoneForwards;
                CRUCIBLE_TEST_ASSERT(kTest, bt.boundary_sources.of(Source::forward_mark) == forwards - 1);
            }
            CRUCIBLE_TEST_ASSERT(kTest, bt.lost_forwards() == 0);
            static_cast<void>(std::move(running).stop());
        });
    ::fixy::check::pass(kTest, "  test_a_rest_loses_no_forward: PASSED\n");
}

// The ring holds the ops before the start, so one pop takes them all.
void test_many_ops_get_no_rest() {
    constexpr std::uint32_t kManyOps = 64;
    TraceRig rig{};
    crucible::with_background_thread(eff::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
                                     [&rig](BackgroundThread const& bt, auto stopped) noexcept {
                                         stopped.fix_drain_rest(kTest, kOneDay);
                                         record(rig, kManyOps);
                                         auto running =
                                             std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
                                         while (bt.total_processed.load_acquire() < kManyOps)
                                             pause_a_moment();
                                         CRUCIBLE_TEST_ASSERT(kTest, bt.drain_rests(nondet()) == 0);
                                         static_cast<void>(std::move(running).stop());
                                     });
    ::fixy::check::pass(kTest, "  test_many_ops_get_no_rest: PASSED\n");
}

}  // namespace

int main() {
    test_a_flush_and_a_stop_end_a_rest();
    test_a_rest_loses_no_forward();
    test_many_ops_get_no_rest();
    return 0;
}
