// The pipeline thread of a BackgroundThread starts with start() of the Stopped
// handle and joins with stop() of the Running handle, and the end of the frame
// joins a pipeline that runs.  A start after stop() reads the ring and the log
// of the frame door, so it continues the stream of ops.  The fixtures
// neg_background_thread_start_takes_no_sides and
// neg_background_thread_start_of_a_running_pipeline show that no start names a
// side, and that no start runs while a pipeline runs.
// The plan target of a thread that never started is PlanTarget{}.
// The tsan preset runs the same binary, so each start and each join has a
// check of ThreadSanitizer.

#include <crucible/BackgroundThread.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/TensorMeta.h>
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

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using crucible::BackgroundThread;
using crucible::MetaIndex;
using crucible::TraceRing;
using crucible::test::TraceRig;

namespace {

constexpr uint64_t kPeriod = 5;
constexpr uint64_t kSchemaBase = 0x300;
constexpr uint64_t kPollNanos = 100000;
constexpr uint64_t kIterations = 8;

[[nodiscard]] ::fixy::InitLoadCtx startup() noexcept {
    return ::fixy::InitLoadCtx{::foundation::effects::testing::init()};
}

// Records kIterations iterations of a loop of kPeriod ops, from the op at
// index first.  Returns the index after the last op.
uint64_t record_loop(TraceRig& rig, uint64_t first) {
    uint64_t index = first;
    for (const uint64_t end = first + kIterations * kPeriod; index < end; ++index) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{kSchemaBase + index % kPeriod};
        entry.shape_hash = crucible::ShapeHash{0x400 + index % kPeriod};
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, MetaIndex::none()));
    }
    return index;
}

// Waits until the pipeline processed each op of the ring.
void wait_for_pipeline(BackgroundThread const& bt, TraceRig const& rig) {
    const fixy::TestRunnerCtx runner{foundation::effects::testing::test()};
    const auto pause = fixy::time::mint_bounded_sleep<kPollNanos>(runner);
    while (bt.total_processed.load_acquire() < rig.ring_total_produced())
        (void)pause.sleep_for(kPollNanos);
}

// The content hashes of the regions of the uncompiled queue, the newest
// first.  A slot of the queue is state of the publish stage, so the read
// runs in a job.  The last published region is the newest one of the queue, and
// the stage has no last region while the queue is empty.
using QueuedHashes = ::fixy::FixedArray<crucible::ContentHash, crucible::PipelineLimits::DEFAULT_UNCOMPILED_QUEUE>;

template <class Stopped>
QueuedHashes queued_hashes(Stopped& stopped) {
    QueuedHashes hashes{};
    stopped.run_on_publish_stage([&hashes](BackgroundThread::PublishStageView& view,
                                           BackgroundThread::PublishStage const& stage) noexcept {
        BackgroundThread::UncompiledRegions const& queue = view.uncompiled_regions();
        for (uint32_t age = 0; age < queue.size(); ++age) {
            crucible::ContentHash const hash =
                view.with_region(stage, queue.at(stage, age),
                                 [](crucible::RegionNode const& region) noexcept { return region.content_hash; })
                    .expect("the store keeps each region of the queue");
            ::fixy::Index<QueuedHashes::size()> const position =
                ::fixy::Index<QueuedHashes::size()>::check(age).expect("the queue holds at most its default capacity");
            hashes.set(position, hash);
        }
        ::fixy::Option<crucible::ContentHash> const last = view.with_active_region(
            stage, [](crucible::RegionNode const& region) noexcept { return region.content_hash; });
        CRUCIBLE_TEST_ASSERT(kTest, last.is_some() == (queue.size() > 0));
        for (crucible::ContentHash const hash : last)
            CRUCIBLE_TEST_ASSERT(kTest, hash == *hashes.get(0).expect("the array holds the newest region"));
    });
    return hashes;
}

constexpr auto kAlloc = ::foundation::effects::testing::test().alloc;

void test_start_and_stop() {
    // Each test holds its own ring and log, and the thread ends with its
    // frame, so the thread ends first.
    TraceRig rig{};
    crucible::with_background_thread(
        kAlloc, rig.ring_side(), rig.log_side(), {}, [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(startup());
            static_cast<void>(record_loop(rig, 0));
            wait_for_pipeline(bt, rig);
            auto stopped_again = std::move(running).stop();
            CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == rig.ring_total_produced());

            // A start after a stop starts a pipeline again.
            auto running_again = std::move(stopped_again).start(startup());
            static_cast<void>(std::move(running_again).stop());
        });
}

void test_end_joins_a_running_pipeline() {
    TraceRig rig{};
    crucible::with_background_thread(kAlloc, rig.ring_side(), rig.log_side(), {},
                                     [](BackgroundThread const& /*bt*/, auto stopped) noexcept {
                                         // The end of the frame stops the pipeline and joins its thread.
                                         static_cast<void>(std::move(stopped).start(startup()));
                                     });
}

// The stream of the restart test.  The first pipeline stops in the middle of
// an iteration.  The ring then takes more ops while no pipeline runs, and the
// second pipeline reads them and the ops after them.
constexpr uint64_t kOpsBeforeStop = 8 * kPeriod + 2;
constexpr uint64_t kOpsWhileStopped = 3 * kPeriod;
constexpr uint64_t kOpsAfterRestart = 8 * kPeriod;
constexpr uint64_t kStreamOps = kOpsBeforeStop + kOpsWhileStopped + kOpsAfterRestart;

// The metadata of the output tensor of the op at index.  The op has no data
// pointer, so the build gives it no slot of the memory plan.  Each iteration has
// storages of another size, so each one gets a build.  An iteration that is equal
// to the one before it gets a build only after a stop, which ends the base of the
// compare (crucible/RegionBase.h), and the two pipelines would then differ.
[[nodiscard]] crucible::TensorMeta output_meta(uint64_t index) noexcept {
    crucible::TensorMeta meta{};
    meta.storage_nbytes = 4096 + 64 * (index / kPeriod);
    meta.set_shape(crucible::vector_tensor_shape(crucible::tensor_dim(static_cast<int64_t>(64 + index % kPeriod))));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.layout = crucible::Layout::Strided;
    return meta;
}

// Records the ops of the stream from the op at index first to the op before
// index end.  Each op before kOpsBeforeStop has one output tensor and a
// record in the log.  Each later op has no tensor and no record, so the
// detect stage takes its position in the log from its cursor.
void record_stream(TraceRig& rig, uint64_t first, uint64_t end) {
    for (uint64_t index = first; index < end; ++index) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{kSchemaBase + index % kPeriod};
        entry.shape_hash = crucible::ShapeHash{0x400 + index % kPeriod};
        MetaIndex meta_start = MetaIndex::none();
        if (index < kOpsBeforeStop) {
            entry.num_outputs = 1;
            const ::fixy::FixedArray<crucible::TensorMeta, 1> record{output_meta(index)};
            meta_start = rig.append_metas(record.view());
            CRUCIBLE_TEST_ASSERT(kTest, meta_start.is_valid());
        }
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, meta_start));
    }
}

// What a pipeline did with a stream: its counts and the hashes of its regions.
struct StreamCounts final {
    uint64_t total_processed = 0;
    uint32_t iterations = 0;
    uint64_t works_built = 0;
    uint64_t regions = 0;
    uint32_t queued = 0;
    QueuedHashes hashes{};
};

template <class Stopped>
StreamCounts counts_of(BackgroundThread const& bt, Stopped& stopped) {
    return StreamCounts{.total_processed = bt.total_processed.load_acquire(),
                        .iterations = bt.iterations_completed.get(),
                        .works_built = bt.works_built(),
                        .regions = bt.uncompiled_regions().total(),
                        .queued = bt.uncompiled_regions().size(),
                        .hashes = queued_hashes(stopped)};
}

// A start after stop() with the same ring and log continues the stream.  The
// detect stage keeps its held ops, its detector and its cursor of the log.
// So the second pipeline reads each op one time, and it gives the regions and
// the release of the log of a pipeline that never stops.  The ops after the
// stop have no record, so each of them holds the cursor of the first run.
// The last floor is then the head of the log.  A second start that set the
// cursor to the tail of the log again would hold the floor at that tail.
void test_start_again_continues_the_stream() {
    TraceRig rig{};
    TraceRig one_rig{};
    const StreamCounts with_stop = crucible::with_background_thread(
        kAlloc, rig.ring_side(), rig.log_side(), {}, [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(startup());
            record_stream(rig, 0, kOpsBeforeStop);
            wait_for_pipeline(bt, rig);
            auto stopped_again = std::move(running).stop();
            CRUCIBLE_TEST_ASSERT(kTest, rig.log_total_released().raw() < rig.log_total_produced().raw()
                                            && "the first pipeline holds no op with a record of the log");

            record_stream(rig, kOpsBeforeStop, kOpsBeforeStop + kOpsWhileStopped);
            auto running_again = std::move(stopped_again).start(startup());
            record_stream(rig, kOpsBeforeStop + kOpsWhileStopped, kStreamOps);
            wait_for_pipeline(bt, rig);
            auto stopped_at_the_end = std::move(running_again).stop();
            return counts_of(bt, stopped_at_the_end);
        });
    const StreamCounts control =
        crucible::with_background_thread(kAlloc, one_rig.ring_side(), one_rig.log_side(), {},
                                         [&one_rig](BackgroundThread const& bt, auto stopped) noexcept {
                                             auto running = std::move(stopped).start(startup());
                                             record_stream(one_rig, 0, kStreamOps);
                                             wait_for_pipeline(bt, one_rig);
                                             auto stopped_at_the_end = std::move(running).stop();
                                             return counts_of(bt, stopped_at_the_end);
                                         });

    CRUCIBLE_TEST_ASSERT(kTest, rig.ring_total_produced() == kStreamOps && one_rig.ring_total_produced() == kStreamOps);
    CRUCIBLE_TEST_ASSERT(kTest,
                         with_stop.total_processed == kStreamOps && "the second pipeline read an op twice or lost one");
    CRUCIBLE_TEST_ASSERT(kTest, control.total_processed == kStreamOps);
    CRUCIBLE_TEST_ASSERT(kTest, with_stop.iterations == control.iterations);
    CRUCIBLE_TEST_ASSERT(kTest, with_stop.works_built == control.works_built);
    CRUCIBLE_TEST_ASSERT(kTest, control.regions > 0 && "the stream gave no region");
    CRUCIBLE_TEST_ASSERT(kTest, with_stop.regions == control.regions);
    for (uint32_t age = 0; age < control.queued; ++age) {
        CRUCIBLE_TEST_ASSERT(kTest,
                             *with_stop.hashes.get(age).expect("the queue holds at most its default capacity")
                                     == *control.hashes.get(age).expect("the queue holds at most its default capacity")
                                 && "the second pipeline gave a region that a pipeline with no stop does not give");
    }
    CRUCIBLE_TEST_ASSERT(kTest, one_rig.log_total_released() == one_rig.log_total_produced());
    CRUCIBLE_TEST_ASSERT(kTest, rig.log_total_released() == one_rig.log_total_released()
                                    && "the second start moved the cursor of the log");
}

// Sleeps for 30 polls, a time longer than the spin of a stage and the longest
// wait of the drain stage for more ops, so each stage of an idle pipeline parks
// with no deadline before the sleep ends.
void sleep_past_the_spin() {
    const fixy::TestRunnerCtx runner{foundation::effects::testing::test()};
    const auto pause = fixy::time::mint_bounded_sleep<kPollNanos>(runner);
    for (uint32_t poll = 0; poll < 30; ++poll)
        (void)pause.sleep_for(kPollNanos);
}

// Posts one job that counts its run.
template <class Handle>
void post_counted_job(Handle& handle, uint32_t& served) {
    handle.run_on_publish_stage([&served](BackgroundThread::PublishStageView& /*view*/,
                                          BackgroundThread::PublishStage const& /*stage*/) noexcept { ++served; });
}

// Each stage of an idle pipeline parks with no deadline.  A record wakes the
// parked drain stage, a push of a stage wakes the parked stage after it, and
// a post wakes the parked publish stage.  So after each idle time the ops of
// a loop reach total_processed, and the post of a job returns.  A lost wake
// leaves wait_for_pipeline or the post waiting, and the test times out.  A
// start after a stop parks on the same words again, so the second run checks
// that no stop leaves a stale parked word.
void test_parked_stages_wake_for_records_and_jobs() {
    constexpr uint32_t kRounds = 12;
    TraceRig rig{};
    crucible::with_background_thread(
        kAlloc, rig.ring_side(), rig.log_side(), {}, [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            uint32_t served = 0;
            uint64_t next = 0;
            auto running = std::move(stopped).start(startup());
            for (uint32_t round = 0; round < kRounds; ++round) {
                sleep_past_the_spin();
                next = record_loop(rig, next);
                wait_for_pipeline(bt, rig);
                sleep_past_the_spin();
                post_counted_job(running, served);
                CRUCIBLE_TEST_ASSERT(kTest, served == round + 1 && "a post to a parked publish stage was not served");
            }
            auto stopped_again = std::move(running).stop();
            // With no publish stage, the post runs the job on the caller.
            post_counted_job(stopped_again, served);
            CRUCIBLE_TEST_ASSERT(kTest, served == kRounds + 1);

            auto running_again = std::move(stopped_again).start(startup());
            for (uint32_t round = 0; round < kRounds; ++round) {
                sleep_past_the_spin();
                post_counted_job(running_again, served);
                next = record_loop(rig, next);
                wait_for_pipeline(bt, rig);
            }
            static_cast<void>(std::move(running_again).stop());
            CRUCIBLE_TEST_ASSERT(kTest, served == 2 * kRounds + 1);
            CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == rig.ring_total_produced());
        });
}

// The plan target of a thread that never started is PlanTarget{}, so a test
// of a memory plan uses PlanTarget{} with no thread (PlanTarget of
// BackgroundThread.h).
// The ops of one marked iteration: three equal layers of 12 ops and a tail of
// 10 ops.  The first op holds its own shape, as the step mark folded into its
// guard word gives it.
constexpr uint64_t kLayerOps = 12;
constexpr uint64_t kMarkedIterationOps = 3 * kLayerOps + 10;
constexpr uint64_t kMarkedIterations = 12;

[[nodiscard]] TraceRing::Entry marked_iteration_op(uint64_t position) {
    TraceRing::Entry entry{};
    const bool is_layer = position < 3 * kLayerOps;
    entry.schema_hash = crucible::SchemaHash{is_layer ? 0x500 + position % kLayerOps : 0x600 + position};
    entry.shape_hash = crucible::ShapeHash{position == 0 ? uint64_t{0x4700} : uint64_t{0x470}};
    return entry;
}

// The detect stage runs far behind the producer: the producer records each
// iteration and puts its step mark into the queue before the pipeline starts,
// so the detect stage reads each mark long after its op went into the ring.
// Each mark carries the point at which the producer set it, and the detect
// stage gives it to the detector when the op at that point is next.  So each
// boundary is a whole iteration at a step mark, with no layer square of the
// periodicity search: the iterations from the third one on, one boundary for
// each.
void test_marks_land_at_their_points_when_the_detect_stage_runs_behind() {
    using crucible::IterationDetector;
    using Source = IterationDetector::BoundarySource;
    TraceRig rig{};
    crucible::with_background_thread(
        kAlloc, rig.ring_side(), rig.log_side(), {}, [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            for (uint64_t iteration = 0; iteration < kMarkedIterations; ++iteration) {
                bt.note_mark(IterationDetector::MarkKind::iteration_entry, rig.ring_total_produced());
                for (uint64_t position = 0; position < kMarkedIterationOps; ++position)
                    CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(marked_iteration_op(position), MetaIndex::none()));
            }
            auto running = std::move(stopped).start(startup());
            wait_for_pipeline(bt, rig);
            static_cast<void>(std::move(running).stop());
            CRUCIBLE_TEST_ASSERT(kTest, bt.boundary_sources.of(Source::iteration_mark) == kMarkedIterations - 2);
            CRUCIBLE_TEST_ASSERT(kTest, bt.boundary_sources.of(Source::periodicity) == 0
                                            && bt.boundary_sources.of(Source::forward_mark) == 0);
            CRUCIBLE_TEST_ASSERT(kTest, bt.iterations_completed.get() == kMarkedIterations - 2);
        });
}

// The producer records forwards of a wrapped module, each with its entry and
// its exit, and other ops between them that no earlier op equals.  The
// pipeline starts after the last one, so the detect stage reads each mark far
// behind.
struct ForwardsBehind final {
    // The forwards that became an iteration, and those that the queue of the marks lost.
    uint32_t cut = 0;
    uint64_t lost = 0;
};
[[nodiscard]] ForwardsBehind record_forwards_behind(uint64_t forwards) {
    using crucible::IterationDetector;
    using Source = IterationDetector::BoundarySource;
    TraceRig rig{};
    ForwardsBehind behind{};
    crucible::with_background_thread(
        kAlloc, rig.ring_side(), rig.log_side(), {},
        [&rig, &behind, forwards](BackgroundThread const& bt, auto stopped) noexcept {
            uint64_t other_schema = 0x7000;
            for (uint64_t forward = 0; forward < forwards; ++forward) {
                bt.note_mark(IterationDetector::MarkKind::forward_entry, rig.ring_total_produced());
                for (uint64_t position = 0; position < kMarkedIterationOps; ++position)
                    CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(marked_iteration_op(position), MetaIndex::none()));
                bt.note_exit({.length = kMarkedIterationOps,
                              .model = IterationDetector::ModelNumber{3},
                              .is_whole = true,
                              .use = IterationDetector::ModelUse{0xFFFF}},
                             rig.ring_total_produced());
                for (uint64_t other = 0; other < 3; ++other) {
                    TraceRing::Entry entry{};
                    entry.schema_hash = crucible::SchemaHash{other_schema++};
                    CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, MetaIndex::none()));
                }
            }
            auto running = std::move(stopped).start(startup());
            wait_for_pipeline(bt, rig);
            static_cast<void>(std::move(running).stop());
            CRUCIBLE_TEST_ASSERT(kTest, bt.boundary_sources.of(Source::iteration_mark) == 0);
            behind = {.cut = bt.boundary_sources.of(Source::forward_mark), .lost = bt.lost_forwards()};
        });
    return behind;
}

// Each forward after the first one is an iteration when no mark is lost.  The 32 near
// marks hold the first 16 forwards, and they stay until the detect stage takes them.
// The queue holds the newest 2,048 marks, and a read skips the oldest one, because
// the producer can write its slot at any time.  So with 1,200 forwards the detector
// gets the first 16 ones, no mark of the next 160 ones, and then the exit of one with
// no entry.  That exit is no iteration, and 1,023 whole forwards follow it.  No exit
// joins two forwards, and the 161 ones between the two runs count as lost.
void test_exits_land_at_their_points_when_the_detect_stage_runs_behind() {
    ForwardsBehind const few = record_forwards_behind(12);
    CRUCIBLE_TEST_ASSERT(kTest, few.cut == 11 && few.lost == 0);
    ForwardsBehind const many = record_forwards_behind(1000);
    CRUCIBLE_TEST_ASSERT(kTest, many.cut == 999 && many.lost == 0);
    ForwardsBehind const too_many = record_forwards_behind(1200);
    CRUCIBLE_TEST_ASSERT(kTest, too_many.cut == 15 + 1023 && too_many.lost == 161);
}

void test_plan_target_before_start_is_the_default() {
    TraceRig rig{};
    BackgroundThread::PlanTarget const unstarted = crucible::with_background_thread(
        kAlloc, rig.ring_side(), rig.log_side(), {},
        [](BackgroundThread const& /*bt*/, auto stopped) noexcept { return stopped.plan_target(); });
    BackgroundThread::PlanTarget const preset{};
    CRUCIBLE_TEST_ASSERT(kTest, unstarted.rank == preset.rank && unstarted.world_size == preset.world_size
                                    && unstarted.device_capability.value() == preset.device_capability.value()
                                    && "the plan target of a thread that never started is not PlanTarget{}");
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_start_and_stop();
    test_end_joins_a_running_pipeline();
    test_start_again_continues_the_stream();
    test_parked_stages_wake_for_records_and_jobs();
    test_marks_land_at_their_points_when_the_detect_stage_runs_behind();
    test_exits_land_at_their_points_when_the_detect_stage_runs_behind();
    test_plan_target_before_start_is_the_default();
    ::fixy::check::pass(test, "test_background_thread_start_stop: PASSED\n");
    return 0;
}
