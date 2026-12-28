// A commit marker goes from the detect stage to the publish stage in one block:
// the build stage builds the marker that it sends in the storage of the marker
// that it received.
//
//   - Each batch of the pipeline takes seven blocks: the box of the trace batch,
//     its five columns and the marker of the detect stage.  The build stage
//     takes none.
//   - The regions come out in the order of their ops, each with the hash of the
//     canonical fold of its ops, and the marker of a batch comes after the
//     regions of that batch.
//
// The test records one op and then flushes, so each op is a batch of its own.  A
// record wakes only an idle drain stage, and a deadline makes one idle.  So the
// test of the blocks takes the deadline from the drain and makes it leave its idle
// state first.  Then only the ask of a flush ends a wait, each flush gives one
// batch, and the count of the batches does not depend on the schedule.  The
// wrappers of foundation/heap_call_counts.h count the takes of each thread.

#include "foundation/heap_call_counts.h"
#include "trace_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WaitBudget.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
using crucible::BackgroundThread;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// Waits until the drain stage sleeps on the word of the ring.  Each wake of the
// test before the first op meets a drain that sleeps, so the drain sleeps when it
// began one sleep more than the ring counts wakes.
void wait_for_drain_sleep(crucible::test::TraceRig const& rig) noexcept {
    constexpr std::uint64_t kPollNanos = 100000;
    auto const pause = ::fixy::time::mint_bounded_sleep<kPollNanos>(kTest);
    while (rig.ring_consumer_sleeps() - rig.ring_consumer_wakes() != 1)
        static_cast<void>(pause.sleep_for(kPollNanos));
}

// Makes the drain stage leave its idle state, in which one record ends its wait.
// The exit of a forward asks the drain, and the drain answers with one batch that
// holds no op.  It then waits for more ops, for an ask or for a stop.
void end_idle_wait(crucible::test::TraceRig const& rig, BackgroundThread const& bt) noexcept {
    wait_for_drain_sleep(rig);
    bt.note_exit({.length = 1, .model = crucible::IterationDetector::ModelNumber{1}, .is_whole = true, .use = {}}, 0);
    wait_for_drain_sleep(rig);
}

// Records one op and waits until the publish stage counted it, so the drain
// stage pops this op alone.
void record_one_batch(crucible::test::TraceRig& rig, BackgroundThread const& bt, crucible::SchemaHash schema,
                      crucible::ShapeHash shape) noexcept {
    crucible::TraceRing::Entry entry{};
    entry.schema_hash = schema;
    entry.shape_hash = shape;
    CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry));
    CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
}

// The blocks that a batch takes: the box of the trace batch, its five columns and the
// marker of the detect stage.
constexpr std::size_t kTakesOfABatch = 7;

// The takes of one run of the pipeline over the batches, from its start to its
// join.  Each op has a hash of its own, so the detector finds no iteration and the
// pipeline builds no region.  The count of the ops stays below the 384 windows of
// the first bucket of the detector and the 1,024 ops of its first chunk, so no
// state grows after the first window.
[[nodiscard]] std::size_t takes_of_run(std::uint64_t batches) {
    CRUCIBLE_TEST_ASSERT(kTest, batches < 384);
    crucible::test::TraceRig rig{};
    std::size_t const before = crucible::test::heap_takes();
    crucible::with_background_thread(
        eff::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
        [&rig, batches](BackgroundThread const& bt, auto stopped) noexcept {
            stopped.fix_drain_budget(kTest, ::foundation::os::WaitBudget::zero());
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
            end_idle_wait(rig, bt);
            for (std::uint64_t batch = 0; batch < batches; ++batch) {
                record_one_batch(rig, bt, crucible::SchemaHash{0x1000 + batch}, crucible::ShapeHash{0x2000 + batch});
            }
            static_cast<void>(std::move(running).stop());
        });
    return crucible::test::heap_takes() - before;
}

// True in a build where each take of the door is a call that the wrappers see.  A
// build with one of the two sanitizers keeps the door out of line, because its
// runtime puts its own allocator there (cmake/HeapDoor.cmake).  In another build,
// the compiler can inline a take, and the count then misses it.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool kIsEachTakeACall = true;
#else
constexpr bool kIsEachTakeACall = false;
#endif

// Two runs differ only in the count of their batches, so the takes of the start
// and of the end cancel.  Only a build where each take is a call decides the count.
void test_a_batch_takes_its_blocks() {
    constexpr std::uint64_t kFewBatches = 64;
    constexpr std::uint64_t kManyBatches = 192;
    std::size_t const few = takes_of_run(kFewBatches);
    std::size_t const many = takes_of_run(kManyBatches);
    ::fixy::report(::fixy::Sink::Out, "  takes: {} for {} batches, {} for {} batches\n", few, kFewBatches, many,
                   kManyBatches);
    if constexpr (kIsEachTakeACall) {
        CRUCIBLE_TEST_ASSERT(kTest, many - few == kTakesOfABatch * (kManyBatches - kFewBatches));
    }
}

// The three runs of iterations of the order test: two shapes, and the first one
// again.
constexpr std::uint64_t kOpsOfAnIteration = 8;
constexpr std::uint64_t kIterationsOfARun = 6;
constexpr ::fixy::FixedArray<std::uint64_t, 3> kFamilies{std::uint64_t{0xA0000}, std::uint64_t{0xB0000},
                                                         std::uint64_t{0xA0000}};

// What the region callback saw.  The publish stage writes it, and the test reads it
// after the join.
struct Published final {
    // The family of each region, in the order of the callbacks.
    ::fixy::SegmentList<std::uint64_t> families{};
    std::uint64_t wrong_hashes = 0;
    // The regions whose callback ran after the marker of their batch.
    std::uint64_t late_regions = 0;
    // The ops up to the batch in flight, and the thread that counts the ops of
    // each marker.  The test sets the thread before the start.
    ::fixy::Atomic<std::uint64_t> recorded{0u};
    ::fixy::Option<::fixy::Ref<BackgroundThread const>> thread{::fixy::none};

    void on_region_ready(crucible::MakeRegionCtx const& ctx, BackgroundThread::PublishStage const& /*stage*/,
                         BackgroundThread::PublishedRegion const& ready) noexcept {
        crucible::DagRef<crucible::RegionNode const> const region = ready.region;
        crucible::ContentHash const canonical = crucible::compute_content_hash(
            region->ops.view(), ::fixy::mint_refined<crucible::foldable_hash>(region->numerics));
        if (canonical != region->content_hash) ++wrong_hashes;
        ::fixy::Ref<BackgroundThread const> const counting =
            ::fixy::Option<::fixy::Ref<BackgroundThread const>>{thread}.expect("the test sets the thread first");
        if (counting->total_processed.load_acquire() >= recorded.load_acquire()) ++late_regions;
        families.append(ctx.cap().alloc, region->op_at(0).schema_hash.raw() & 0xF0000);
    }
};

void test_regions_keep_their_order_and_their_hashes() {
    Published published{};
    BackgroundThread::RegionReadyCall const on_ready =
        BackgroundThread::RegionReadyCall::bind<&Published::on_region_ready>(published);
    crucible::test::TraceRig rig{};
    std::uint64_t const processed = crucible::with_background_thread(
        eff::testing::test().alloc, rig.ring_side(), rig.log_side(),
        {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready)))},
        [&rig, &published](BackgroundThread const& bt, auto stopped) noexcept {
            published.thread = ::fixy::some(::fixy::erase_brand(::fixy::to(bt)));
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
            for (std::uint64_t const family : kFamilies) {
                for (std::uint64_t op = 0; op < kIterationsOfARun * kOpsOfAnIteration; ++op) {
                    published.recorded.store_release(rig.ring_total_produced() + 1);
                    record_one_batch(rig, bt, crucible::SchemaHash{family + op % kOpsOfAnIteration},
                                     crucible::ShapeHash{0x5000 + op % kOpsOfAnIteration});
                }
            }
            std::uint64_t const count = bt.total_processed.load_acquire();
            static_cast<void>(std::move(running).stop());
            return count;
        });

    CRUCIBLE_TEST_ASSERT(kTest, processed == rig.ring_total_produced());
    CRUCIBLE_TEST_ASSERT(kTest, published.wrong_hashes == 0);
    CRUCIBLE_TEST_ASSERT(kTest, published.late_regions == 0);

    // Each family gives at least one region, and the regions change their family
    // two times, as the ops do.
    std::uint64_t changes = 0;
    ::fixy::Option<std::uint64_t> last{::fixy::none};
    for (std::uint64_t const family : published.families) {
        if (last.is_some_and([family](std::uint64_t before) noexcept { return before != family; })) ++changes;
        last = ::fixy::some(family);
    }
    CRUCIBLE_TEST_ASSERT(kTest, changes == kFamilies.size() - 1);
    ::fixy::report(::fixy::Sink::Out, "  regions: {} in {} runs of iterations\n", published.families.size(),
                   kFamilies.size());
}

}  // namespace

int main() {
    test_a_batch_takes_its_blocks();
    test_regions_keep_their_order_and_their_hashes();
    crucible::test::require_one_allocator(kTest);
    return 0;
}
