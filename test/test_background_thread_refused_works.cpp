// A work that the build refuses counts as refused, with the kind of its
// refusal, and not as built.
//
// Each op of the loop has one input and no index into the metadata log, as an
// op that the foreground records while the log is full.  So the build stage
// refuses each work with MetaLogOverflow.  The count of built works stays at
// zero, the count of the refusals of that kind holds each work, and no region
// leaves the pipeline.

#include <crucible/BackgroundThread.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <fixy/Ctx.h>
#include <fixy/os/Time.h>

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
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

// The ops of one iteration of the loop, and the iterations that the test
// records.
constexpr uint64_t kPeriod = 7;
constexpr uint64_t kIterations = 40;
constexpr uint64_t kSchemaBase = 0x100;
constexpr uint64_t kPollNanos = 100000;

// Records the op at position index of the loop: one input, and no index into
// the metadata log.
void record_without_meta(TraceRig& rig, uint64_t index) {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{kSchemaBase + index % kPeriod};
    entry.shape_hash = crucible::ShapeHash{0x200 + index % kPeriod};
    entry.num_inputs = 1;
    CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, MetaIndex::none()));
}

// Waits until the pipeline processed each op of the ring.
void wait_for_pipeline(BackgroundThread const& bt, TraceRig const& rig) {
    const fixy::TestRunnerCtx runner{foundation::effects::testing::test()};
    const auto pause = fixy::time::mint_bounded_sleep<kPollNanos>(runner);
    while (bt.total_processed.load_acquire() < rig.ring_total_produced())
        (void)pause.sleep_for(kPollNanos);
}

template <class Stopped>
void check_refused_works(TraceRig& rig, BackgroundThread const& bt, Stopped stopped) noexcept {
    for (uint64_t index = 0; index < kIterations * kPeriod; ++index)
        record_without_meta(rig, index);
    auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
    wait_for_pipeline(bt, rig);
    auto stopped_again = std::move(running).stop();
    static_cast<void>(stopped_again);

    const uint64_t overflows = bt.works_refused(BackgroundThread::BuildRefusal::MetaLogOverflow);
    CRUCIBLE_TEST_ASSERT(kTest, overflows > 0 && "the build refused no work of an op with no metadata index");
    CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() == 0 && "a refused work counted as built");
    CRUCIBLE_TEST_ASSERT(kTest, bt.works_refused(BackgroundThread::BuildRefusal::MetaOutOfOrder) == 0
                                    && bt.works_refused(BackgroundThread::BuildRefusal::RunCountMismatch) == 0
                                    && bt.works_refused(BackgroundThread::BuildRefusal::MetaRunNotPublished) == 0
                                    && bt.works_refused(BackgroundThread::BuildRefusal::EntryPastTheLadder) == 0
                                    && bt.works_refused(BackgroundThread::BuildRefusal::OpsPastTheSources) == 0
                                    && bt.works_refused(BackgroundThread::BuildRefusal::ScratchFull) == 0
                                    && "a refusal of another kind");
    CRUCIBLE_TEST_ASSERT(kTest, bt.uncompiled_regions().total() == 0 && "a refused work published a region");
}

void test_refused_works_count_as_refused() {
    TraceRig rig{};
    crucible::with_background_thread(::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
                                     [&rig](BackgroundThread const& bt, auto stopped) noexcept {
                                         check_refused_works(rig, bt, std::move(stopped));
                                     });
}

}  // namespace

int main() {
    test_refused_works_count_as_refused();
    return 0;
}
