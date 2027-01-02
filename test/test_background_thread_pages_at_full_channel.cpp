// The metadata log gets pages for a program that records while the pipeline stands still.
//
// The host holds the build stage in its first request for memory (test/refused_stages.h).  The works then fill the channel
// of the build stage, the detect stage waits, and the batches fill the channel of the detect stage.  So the drain stage
// waits in a push, and it takes no op from the trace ring.  The program records on, and the publish stage has no work.
//
// The program takes a quarter of the ready segments at a time, and then it waits until the log has ready segments again.
// Only a tell of the drain stage brings them.  The program takes more segments than the publish stage can make after its
// last step, and it meets no segment without pages.  A drain stage that tells nothing in its wait gives no pages, and the
// test then ends at its time limit.

#include "refused_stages.h"
#include "test_harness.h"
#include "trace_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/MetaLog.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
using crucible::BackgroundThread;
using crucible::MetaLog;
using crucible::TensorMeta;
using crucible::TraceRing;
using crucible::test::Asker;
using crucible::test::pause_a_moment;
using crucible::test::plan;
using crucible::test::TraceRig;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// An op that fills its frame with records, so few ops take a segment, and the trace ring has room for all of them.
constexpr std::uint32_t kWide = crucible::kStackRecords;
constexpr std::uint64_t kOpsOfASegment = MetaLog::SEGMENT_RECORDS / kWide;
constexpr std::uint64_t kQuarter = MetaLog::RECORD_READY / 4;
// The quarters that the program takes while the stages stand still: two times the most ready segments.
constexpr std::uint64_t kQuarters = 2 * MetaLog::MOST_READY / kQuarter;

void record_wide_op(TraceRig& rig) noexcept {
    ::fixy::FixedArray<TensorMeta, kWide> records{};
    for (auto const index : records.indices())
        records.set(index, crucible::test::synthetic_meta(crucible::SyntheticAddress{(index.raw() + 1) << 16}));
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{0x1000};
    entry.shape_hash = crucible::ShapeHash{0x9000};
    entry.num_inputs = kWide - 1;
    entry.num_outputs = 1;
    CRUCIBLE_FATAL_INVARIANT(crucible::test::with_synthetic_op(
        entry, records, kWide, [&rig](crucible::ValidatedOp const& valid) noexcept { return rig.record(valid); }));
}

// True when the drain stage left ops in the ring for some hundred moments.  A stage that runs empties the ring in one of
// them.
[[nodiscard]] bool does_the_drain_stand_still(TraceRig const& rig) noexcept {
    constexpr std::uint32_t kMoments = 300;
    for (std::uint32_t moment = 0; moment < kMoments; ++moment) {
        if (rig.ring_size().peek() == 0) return false;
        pause_a_moment();
    }
    return true;
}

void test_a_waiting_drain_stage_tells_of_the_pages() {
    TraceRig rig{};
    crucible::with_background_thread(
        kTest.cap().alloc, rig.ring_side(), rig.log_side(), {},
        [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
            plan.holds_the_first.store_release(true);
            crucible::test::plant(Asker::the_build_stage, 0, 0);
            std::uint32_t iterations = 0;
            do {
                crucible::test::record_ops(rig, 0, crucible::test::kLarge);
                ++iterations;
            } while (!does_the_drain_stand_still(rig));

            auto const log = rig.log_view();
            std::uint64_t const late = log->late_segments();
            for (std::uint64_t quarter = 0; quarter < kQuarters; ++quarter) {
                while (log->ready_segments() < 2 * kQuarter)
                    pause_a_moment();
                for (std::uint64_t op = 0; op < kQuarter * kOpsOfASegment; ++op)
                    record_wide_op(rig);
            }
            CRUCIBLE_TEST_ASSERT(kTest, log->late_segments() == late && "the program met a segment with no pages");
            CRUCIBLE_TEST_ASSERT(kTest, rig.ring_size().peek() >= kQuarters * kQuarter * kOpsOfASegment
                                            && "the drain stage took ops, so it did not wait");

            plan.holds_the_first.store_release(false);
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            static_cast<void>(crucible::test::lift());
            static_cast<void>(std::move(running).stop());
            ::fixy::report(::fixy::Sink::Out, "  {} iterations, then {} segments with pages\n", iterations,
                           kQuarters * kQuarter);
        });
    ::fixy::check::pass(kTest, "  test_a_waiting_drain_stage_tells_of_the_pages: PASSED\n");
}

}  // namespace

int main() {
    test_a_waiting_drain_stage_tells_of_the_pages();
    ::fixy::check::pass(kTest, "test_background_thread_pages_at_full_channel: all tests passed\n");
    return 0;
}
