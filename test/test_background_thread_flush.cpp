// A flush of a BackgroundThread waits until the pipeline processed each op
// that the ring held at the call, or until no pipeline thread runs.  A flush
// after stop() with an op left in the ring gives pipeline_stopped at once,
// and does not hang.  A start after the stop reads the op, and a flush then
// gives Unit.  The wait spins and then parks, so only a context that owns
// Block and Nondet can flush.  A flush over many batches pays at most one
// notify of the publish stage.
//
// The tsan preset runs the same binary, so each notify and each park has a
// check of ThreadSanitizer.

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

// The context of the test, which each check of the Check family takes, and
// which owns Block and Nondet for the flush.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using crucible::BackgroundThread;
using crucible::FlushRefusal;
using crucible::MetaIndex;
using crucible::TraceRing;
using crucible::test::RigLog;
using crucible::test::RigRing;

namespace {

// A flush parks, so its context owns Block and Nondet.  The foreground
// context of the hot path owns neither.
template <class Ctx>
concept Flushes = requires(BackgroundThread const& bt, Ctx const& ctx) { bt.flush(ctx); };
static_assert(Flushes<::fixy::TestRunnerCtx> && Flushes<::fixy::InitLoadCtx> && Flushes<::fixy::BgLoadCtx>);
static_assert(!Flushes<::fixy::HotFgCtx>, "the hot path does not wait in the kernel");
static_assert(!Flushes<::fixy::BgDrainCtx> && !Flushes<::fixy::ColdInitCtx>,
              "a context with no Block and no Nondet does not park");

constexpr uint64_t kPeriod = 5;
constexpr uint64_t kSchemaBase = 0x700;
constexpr uint64_t kIterations = 8;
// The ops of the test of a flush over many batches: a fourth of the capacity
// of the ring, so the ring never refuses an op.
constexpr uint64_t kManyOps = TraceRing::CAPACITY / 4;

[[nodiscard]] ::fixy::InitLoadCtx startup() noexcept {
    return ::fixy::InitLoadCtx{::foundation::effects::testing::init()};
}

// Each case has a ring of its own, so a case reads only its own ops.  The
// ops take no record, so the cases share one metadata log, and the test holds
// one log of the size of a Vigil, not one for each case.  Main holds the log,
// and each thread ends with its frame, so each thread ends first.

// Records count ops of a loop of kPeriod ops, from the op at index first.
// Returns the index after the last op.
uint64_t record_ops(RigRing& ring, uint64_t first, uint64_t count) {
    uint64_t index = first;
    for (const uint64_t end = first + count; index < end; ++index) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{kSchemaBase + index % kPeriod};
        entry.shape_hash = crucible::ShapeHash{0x800 + index % kPeriod};
        CRUCIBLE_TEST_ASSERT(kTest, ring.append_entry(entry, MetaIndex::none()));
    }
    return index;
}

// The thread of each case stands in the frame of with_background_thread, after
// the ring of the case.
constexpr auto kAlloc = ::foundation::effects::testing::test().alloc;

// The first flush after an op waits for the first fill of the metadata log.  With small pages the log
// then holds its whole lead.  A flush before the first op waits for nothing, so it does not change that.
void test_the_first_flush_waits_for_the_first_fill() {
    RigRing ring{};
    RigLog log{MetaIndex{0}, crucible::MetaLog::DEFAULT_BUDGET, crucible::LogPages::small};
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == crucible::MetaLog::START_READY);
    crucible::with_background_thread(
        kAlloc, ring.side(), log.side(), {}, [&ring, &log](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(startup());
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            static_cast<void>(record_ops(ring, 0, 1));
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == crucible::MetaLog::MOST_READY);
            static_cast<void>(std::move(running).stop());
        });
}

// A flush of a pipeline that runs waits for each op, and gives Unit.
void test_flush_of_a_running_pipeline(RigLog& shared_log) {
    RigRing ring{};
    crucible::with_background_thread(
        kAlloc, ring.side(), shared_log.side(), {}, [&ring](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(startup());
            static_cast<void>(record_ops(ring, 0, kIterations * kPeriod));
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == ring.total_produced());
            static_cast<void>(std::move(running).stop());
        });
}

// A flush over many batches pays at most one notify of the publish stage: the
// stage notifies only when its count reaches the target of the flush, and not
// after each batch.  The ring takes the ops faster than the drain takes them,
// so the flush waits over many batches.
void test_a_flush_over_many_batches_pays_one_notify(RigLog& shared_log) {
    RigRing ring{};
    crucible::with_background_thread(
        kAlloc, ring.side(), shared_log.side(), {}, [&ring](BackgroundThread const& bt, auto stopped) noexcept {
            ::foundation::effects::cap::Nondet const nondet =
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(kTest);
            auto running = std::move(stopped).start(startup());
            uint64_t const before = bt.flush_notifies(nondet);
            static_cast<void>(record_ops(ring, 0, kManyOps));
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush_notifies(nondet) <= before + 1);
            static_cast<void>(std::move(running).stop());
        });
}

// The ring takes an op after stop(), and no pipeline thread reads it.  The
// flush gives pipeline_stopped at once.  A start reads the op, and the flush
// then gives Unit.
void test_flush_of_a_stopped_pipeline(RigLog& shared_log) {
    RigRing ring{};
    crucible::with_background_thread(
        kAlloc, ring.side(), shared_log.side(), {}, [&ring](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(startup());
            const uint64_t before_stop = record_ops(ring, 0, kIterations * kPeriod);
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            auto stopped_again = std::move(running).stop();

            static_cast<void>(record_ops(ring, before_stop, 1));
            const crucible::FlushResult refused = bt.flush(kTest);
            CRUCIBLE_TEST_ASSERT(kTest, refused.is_err_and([](FlushRefusal why) noexcept {
                return why == FlushRefusal::pipeline_stopped;
            }) && "a flush of a stopped pipeline with an op in the ring gives pipeline_stopped");
            CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() < ring.total_produced());

            auto running_again = std::move(stopped_again).start(startup());
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == ring.total_produced());
            static_cast<void>(std::move(running_again).stop());
        });
}

// After stop(), a flush with no op left in the ring gives Unit.
void test_flush_with_no_op_left_after_stop(RigLog& shared_log) {
    RigRing ring{};
    crucible::with_background_thread(kAlloc, ring.side(), shared_log.side(), {},
                                     [&ring](BackgroundThread const& bt, auto stopped) noexcept {
                                         auto running = std::move(stopped).start(startup());
                                         static_cast<void>(record_ops(ring, 0, kPeriod));
                                         CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                                         static_cast<void>(std::move(running).stop());
                                         CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                                     });
}

// A BackgroundThread that never started gives Unit while its ring holds no
// op.  When the ring takes an op, no pipeline thread runs to read it, so the
// flush gives pipeline_stopped at once.  A start reads the op, and the flush
// then gives Unit.
void test_flush_before_start(RigLog& shared_log) {
    RigRing ring{};
    crucible::with_background_thread(
        kAlloc, ring.side(), shared_log.side(), {}, [&ring](BackgroundThread const& bt, auto stopped) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());

            static_cast<void>(record_ops(ring, 0, 1));
            const crucible::FlushResult refused = bt.flush(kTest);
            CRUCIBLE_TEST_ASSERT(kTest, refused.is_err_and([](FlushRefusal why) noexcept {
                return why == FlushRefusal::pipeline_stopped;
            }) && "a flush of a thread that never started, with an op in its ring, gives pipeline_stopped");

            auto running = std::move(stopped).start(startup());
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == ring.total_produced());
            static_cast<void>(std::move(running).stop());
        });
}

// A second BackgroundThread on a ring that a first one used counts the ops
// of the ring from the tail at its construction.  Its flush of one new op
// ends when its pipeline processed that op, and does not wait for the ops of
// the first one, which its own count never reaches.  The test has a time
// limit in the harness, so a flush that waits with no end fails it.
void test_flush_of_a_second_thread_on_a_used_ring(RigLog& shared_log) {
    RigRing ring{};
    const uint64_t first_end = crucible::with_background_thread(
        kAlloc, ring.side(), shared_log.side(), {}, [&ring](BackgroundThread const& first, auto stopped) noexcept {
            auto running = std::move(stopped).start(startup());
            const uint64_t end = record_ops(ring, 0, kIterations * kPeriod);
            CRUCIBLE_TEST_ASSERT(kTest, first.flush(kTest).is_ok());
            static_cast<void>(std::move(running).stop());
            return end;
        });
    crucible::with_background_thread(kAlloc, ring.side(), shared_log.side(), {},
                                     [&ring, first_end](BackgroundThread const& second, auto stopped) noexcept {
                                         auto running = std::move(stopped).start(startup());
                                         static_cast<void>(record_ops(ring, first_end, 1));
                                         CRUCIBLE_TEST_ASSERT(kTest, second.flush(kTest).is_ok());
                                         CRUCIBLE_TEST_ASSERT(kTest, second.total_processed.load_acquire() == 1);
                                         CRUCIBLE_TEST_ASSERT(kTest, second.count_processed_ring_ops()
                                                                         == ring.total_produced());
                                         static_cast<void>(std::move(running).stop());
                                     });
}

// The publish of each region takes long, and only then does the count grow.
struct SlowRegions final {
    ::fixy::Atomic<uint64_t> published{0};
    void on_region_ready(crucible::MakeRegionCtx const&, BackgroundThread::PublishStage const&,
                         BackgroundThread::PublishedRegion const&) noexcept {
        constexpr uint64_t kPublishNanos = 20000000;
        static_cast<void>(::fixy::time::mint_bounded_sleep<kPublishNanos>(kTest).sleep_for(kPublishNanos));
        static_cast<void>(published.fetch_add_acq_rel(1));
    }
};

// The exit of a forward comes after the last op of it, and the pipeline can be through with that op before.  The
// region of the forward follows from the exit alone.  A flush after the exit covers the region too, so the next
// forward finds it on a host of any speed.  The forwards are equal, so each one after the first has a region.
//
// After a stop, no stage reads an exit, so the flush gives pipeline_stopped.  A start reads it.
void test_a_flush_covers_the_exit_of_a_forward(RigLog& shared_log) {
    constexpr uint64_t kForwards = 8;
    RigRing ring{};
    SlowRegions regions{};
    const BackgroundThread::RegionReadyCall on_ready =
        BackgroundThread::RegionReadyCall::bind<&SlowRegions::on_region_ready>(regions);
    crucible::with_background_thread(
        kAlloc, ring.side(), shared_log.side(),
        {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready)))},
        [&ring, &regions](BackgroundThread const& bt, auto stopped) noexcept {
            const auto run_ops = [&ring, &bt]() {
                bt.note_mark(crucible::IterationDetector::MarkKind::forward_entry, ring.total_produced());
                static_cast<void>(record_ops(ring, 0, kPeriod));
                CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            };
            const auto end_forward = [&ring, &bt]() {
                bt.note_exit({.length = kPeriod,
                              .model = crucible::IterationDetector::ModelNumber{1},
                              .is_whole = true,
                              .use = {}},
                             ring.total_produced());
            };
            auto running = std::move(stopped).start(startup());
            for (uint64_t forward = 0; forward < kForwards; ++forward) {
                run_ops();
                CRUCIBLE_TEST_ASSERT(kTest, regions.published.load_acquire() + 1 == ::fixy::max(forward, uint64_t{1}));
                end_forward();
                CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                CRUCIBLE_TEST_ASSERT(kTest, regions.published.load_acquire() == forward
                                                && "a flush returned before the region of the last forward");
            }

            run_ops();
            auto stopped_again = std::move(running).stop();
            end_forward();
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_err_and([](FlushRefusal why) noexcept {
                return why == FlushRefusal::pipeline_stopped;
            }) && "no stage reads the exit of a forward after the stop");
            auto running_again = std::move(stopped_again).start(startup());
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, regions.published.load_acquire() == kForwards);
            static_cast<void>(std::move(running_again).stop());
        });
}

}  // namespace

int main() {
    test_the_first_flush_waits_for_the_first_fill();
    RigLog shared_log{};
    test_flush_of_a_running_pipeline(shared_log);
    test_a_flush_over_many_batches_pays_one_notify(shared_log);
    test_flush_of_a_stopped_pipeline(shared_log);
    test_flush_with_no_op_left_after_stop(shared_log);
    test_flush_before_start(shared_log);
    test_flush_of_a_second_thread_on_a_used_ring(shared_log);
    test_a_flush_covers_the_exit_of_a_forward(shared_log);
    ::fixy::check::pass(kTest, "test_background_thread_flush: PASSED\n");
    return 0;
}
