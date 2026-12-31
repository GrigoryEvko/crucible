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
    test_many_ops_get_no_rest();
    return 0;
}
