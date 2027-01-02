// A host that refuses memory to the drain stage or to the detect stage, which take the recorded ops in.
//
// A refusal costs a section of the recording and never the process (test/refused_stages.h).
//
//   - A pipeline: one refused request at each place of the two stages.  Each flush returns, and a later iteration gives the
//     region of a run with no refusal.
//   - Forwards with an entry and an exit: one refused request at each place of the detect stage.  No forward that lost an op
//     gives a region.
//   - A drain stage and a detect stage with no memory: a flush and a wait for room tell it at once, the stage rests and does
//     not spin, and no op and no count gets lost, also over a stop.
//   - A program with a full ring and a drain stage with no memory goes on, and it does not wait for each op.

#include "refused_stages.h"
#include "test_harness.h"
#include "trace_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/RoomWait.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Futex.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
using crucible::BackgroundThread;
using crucible::TraceRing;
using crucible::test::Asker;
using crucible::test::kLarge;
using crucible::test::kSmall;
using crucible::test::lift;
using crucible::test::OpRow;
using crucible::test::Pace;
using crucible::test::pause_a_moment;
using crucible::test::plan;
using crucible::test::plant;
using crucible::test::record_ops;
using crucible::test::Region;
using crucible::test::row_of;
using crucible::test::TraceRig;
using crucible::test::Watch;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::Alloc kAlloc = eff::testing::test().alloc;

// Records the ops of an iteration up to the one before end, with the mark of the front end at its first op.  So each region
// starts there, also after a gap.
void record_marked(BackgroundThread const& bt, TraceRig& rig, std::uint32_t end) {
    bt.note_mark(crucible::IterationDetector::MarkKind::iteration_entry, rig.ring_total_produced());
    record_ops(rig, 0, end);
}

constexpr std::uint32_t kHead = crucible::IterationDetector::K;

// True when a flush ended because the host refused a stage the memory for the next op.
[[nodiscard]] bool is_refused(crucible::FlushResult const& flushed) noexcept {
    return flushed.is_err_and(
        [](crucible::FlushRefusal why) noexcept { return why == crucible::FlushRefusal::no_memory; });
}

// Flushes until the pipeline is through with each op, and gives the count of the flushes that a refusal ended.
[[nodiscard]] std::uint64_t flush_to_the_end(BackgroundThread const& bt) {
    std::uint64_t refused = 0;
    while (true) {
        crucible::FlushResult const flushed = bt.flush(kTest);
        if (flushed.is_ok()) return refused;
        CRUCIBLE_TEST_ASSERT(kTest, is_refused(flushed));
        ++refused;
    }
}

// Runs a body with a pipeline that is not started and with the regions that it publishes.
template <class Body>
void with_pipeline(Body const& body) {
    Watch watch{};
    TraceRig rig{};
    BackgroundThread::RegionReadyCall const on_ready =
        BackgroundThread::RegionReadyCall::bind<&Watch::on_region_ready>(watch);
    crucible::with_background_thread(
        kAlloc, rig.ring_side(), rig.log_side(),
        {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready)))},
        [&](BackgroundThread const& bt, auto stopped) noexcept { body(bt, rig, watch, std::move(stopped)); });
}

[[nodiscard]] ::fixy::InitLoadCtx startup() noexcept { return ::fixy::InitLoadCtx{eff::testing::init()}; }

// The region of the program in a pipeline with no refusal.
[[nodiscard]] Region expected_region(std::uint32_t ops) {
    ::fixy::Option<Region> expected{};
    with_pipeline([&expected, ops](BackgroundThread const& bt, TraceRig& rig, Watch& watch, auto stopped) noexcept {
        auto running = std::move(stopped).start(startup());
        for (std::uint32_t iteration = 0; iteration < 2; ++iteration)
            record_marked(bt, rig, ops);
        record_marked(bt, rig, kHead);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok() && watch.publications == 1);
        expected = watch.last;
        static_cast<void>(std::move(running).stop());
    });
    Region const region = std::move(expected).expect("the pipeline gives the region of two equal iterations");
    CRUCIBLE_TEST_ASSERT(kTest, region.has_plan && region.pool_bytes != 0);
    return region;
}

// What a pipeline gave while a stage that takes the ops in got refusals, and after them.
struct Intake {
    std::uint64_t requests = 0;
    std::uint64_t refused_requests = 0;
    std::uint64_t refused_flushes = 0;
    std::uint64_t regions = 0;
    std::uint64_t later_regions = 0;
};

// The marked iterations of a run with a plant, and the ones after it.  A boundary needs two equal iterations, and it reports
// the second one, so the first iteration of a stream gives no region.
constexpr std::uint32_t kMarked = 4;
constexpr std::uint32_t kLaterMarked = 4;

[[nodiscard]] Intake run_intake(Region const& expected, std::uint32_t ops, Asker asker, std::uint64_t first,
                                std::uint64_t count, std::uint64_t given_bytes = 0, Pace pace = Pace::free) {
    Intake intake{};
    with_pipeline([&](BackgroundThread const& bt, TraceRig& rig, Watch& watch, auto stopped) noexcept {
        auto running = std::move(stopped).start(startup());
        plan.holds_the_first.store_release(pace == Pace::behind_a_held_stage);
        plant(asker, first, count, given_bytes);
        for (std::uint32_t iteration = 0; iteration < kMarked; ++iteration)
            record_marked(bt, rig, ops);
        record_marked(bt, rig, kHead);
        plan.holds_the_first.store_release(false);
        intake.refused_flushes = flush_to_the_end(bt);
        intake.requests = lift();
        intake.refused_requests = plan.refusals.load_acquire();
        intake.regions = watch.publications;
        record_ops(rig, kHead, ops);
        for (std::uint32_t iteration = 1; iteration < kLaterMarked; ++iteration)
            record_marked(bt, rig, ops);
        record_marked(bt, rig, kHead);
        CRUCIBLE_TEST_ASSERT(kTest, flush_to_the_end(bt) == 0);
        intake.later_regions = watch.publications - intake.regions;
        CRUCIBLE_TEST_ASSERT(
            kTest, watch.last.is_some_and([&expected](Region const& last) noexcept { return last == expected; }));
        static_cast<void>(std::move(running).stop());
    });
    return intake;
}

// One refused request at each place of the drain stage and of the detect stage.  The drain stage loses no op.  The detect
// stage loses at most the iterations around the refusal, and the later ones give the region.
void test_one_refusal_of_the_intake() {
    constexpr std::uint64_t kMostPlaces = 24;
    Region const expected = expected_region(kLarge);
    for (Asker const asker : ::fixy::FixedArray<Asker, 2>{Asker::the_drain_stage, Asker::the_detect_stage}) {
        std::uint64_t refused_flushes = 0;
        std::uint64_t lost_regions = 0;
        std::uint64_t runs = 0;
        bool was_refused = true;
        for (std::uint64_t refused = 1; was_refused && refused <= kMostPlaces; ++refused, ++runs) {
            Intake const intake = run_intake(expected, kLarge, asker, refused, 1);
            was_refused = intake.requests >= refused;
            CRUCIBLE_TEST_ASSERT(kTest, intake.refused_flushes <= 1);
            std::uint64_t const lost = (kMarked - 1) + kLaterMarked - intake.regions - intake.later_regions;
            CRUCIBLE_TEST_ASSERT(kTest, intake.later_regions + 2 >= kLaterMarked);
            if (asker == Asker::the_drain_stage) CRUCIBLE_TEST_ASSERT(kTest, lost == 0);
            refused_flushes += intake.refused_flushes;
            lost_regions += lost;
        }
        ::fixy::report(::fixy::Sink::Out, "  {} runs, {} refused flushes and {} lost regions\n", runs, refused_flushes,
                       lost_regions);
        // The chunks of the held ops and of the history, the work of an iteration and the marker.
        if (asker == Asker::the_detect_stage) CRUCIBLE_TEST_ASSERT(kTest, lost_regions >= 3);
    }
    ::fixy::check::pass(kTest, "  test_one_refusal_of_the_intake: PASSED\n");
}

// The entry and the exit of a forward, as the front end of PyTorch gives them.
void enter_forward(BackgroundThread const& bt, TraceRig& rig) {
    bt.note_mark(crucible::IterationDetector::MarkKind::forward_entry, rig.ring_total_produced());
}
void exit_forward(BackgroundThread const& bt, TraceRig& rig, std::uint32_t ops, std::uint8_t model) {
    bt.note_exit({.length = ops, .model = crucible::IterationDetector::ModelNumber{model}, .is_whole = true, .use = {}},
                 rig.ring_total_produced());
}
void record_forward(BackgroundThread const& bt, TraceRig& rig, std::uint32_t ops, std::uint8_t model) {
    enter_forward(bt, rig);
    record_ops(rig, 0, ops);
    exit_forward(bt, rig, ops, model);
}

// The program of the forwards.  One batch of the detect stage holds all of them, up to the middle of the last one, because
// the pipeline starts after them.  A refusal loses the rest of its batch.  So these places get a refusal:
//
//   - A last op that gets no chunk of the history.  The first forwards hold 25 ops, so the op of the index 1,024, which
//     begins a chunk, is the last one of a forward.
//   - A last op that gets no bucket of the window table.  The first entry has no exit.  The next forward is longer than two
//     times the ops between the two entries by one op, so the search for a period begins at its last op.
//   - An op before the last entry.  The entry is then in the lost part of the batch, and the ops before the exit are not.
constexpr std::uint32_t kForwardOps = 50;
constexpr std::uint32_t kForwards = 22;
constexpr std::uint32_t kLaterForwards = 3;
constexpr std::uint32_t kOpsOfTheFirstBatch = 30;
constexpr std::uint32_t kOpsWithNoExit = 8;
constexpr std::uint8_t kFirstModel = 1;
constexpr std::uint8_t kModel = 2;

struct Forwards {
    std::uint64_t requests = 0;
    std::uint64_t regions = 0;
    std::uint64_t later_regions = 0;
    ::fixy::Option<Region> region{};
};

// One run of the program, whose detect stage gets no memory for count requests from the one of the number first on.
[[nodiscard]] Forwards run_forwards(std::uint64_t first, std::uint64_t count) {
    Forwards forwards{};
    with_pipeline([&](BackgroundThread const& bt, TraceRig& rig, Watch& watch, auto stopped) noexcept {
        enter_forward(bt, rig);
        record_ops(rig, 0, kOpsWithNoExit);
        record_forward(bt, rig, 2 * kOpsWithNoExit + 1, kFirstModel);
        for (std::uint32_t forward = 1; forward < kForwards; ++forward)
            record_forward(bt, rig, kForwardOps, kModel);
        enter_forward(bt, rig);
        record_ops(rig, 0, kOpsOfTheFirstBatch);
        plant(Asker::the_detect_stage, first, count);
        auto running = std::move(stopped).start(startup());
        static_cast<void>(flush_to_the_end(bt));
        record_ops(rig, kOpsOfTheFirstBatch, kForwardOps);
        exit_forward(bt, rig, kForwardOps, kModel);
        static_cast<void>(flush_to_the_end(bt));
        forwards.requests = lift();
        forwards.regions = watch.publications;
        for (std::uint32_t forward = 0; forward < kLaterForwards; ++forward)
            record_forward(bt, rig, kForwardOps, kModel);
        CRUCIBLE_TEST_ASSERT(kTest, flush_to_the_end(bt) == 0);
        forwards.later_regions = watch.publications - forwards.regions;
        // Each region of the run is equal to the last one.
        CRUCIBLE_TEST_ASSERT(kTest, watch.changes == 0);
        forwards.region = watch.last;
        static_cast<void>(std::move(running).stop());
    });
    return forwards;
}

// One refused request at each place of the detect stage.  A forward that lost an op gives no region, and each region that
// comes is the one of a run with no refusal.
void test_one_refusal_between_forwards() {
    Forwards const whole = run_forwards(1, 0);
    CRUCIBLE_TEST_ASSERT(kTest, whole.regions == kForwards - 1 && whole.later_regions == kLaterForwards);
    CRUCIBLE_TEST_ASSERT(kTest,
                         whole.region.is_some_and([](Region const& region) noexcept { return region.has_plan; }));
    std::uint64_t lost_regions = 0;
    std::uint64_t runs = 0;
    bool was_refused = true;
    for (std::uint64_t refused = 1; was_refused; ++refused, ++runs) {
        Forwards const forwards = run_forwards(refused, 1);
        was_refused = forwards.requests >= refused;
        CRUCIBLE_TEST_ASSERT(kTest, forwards.region == whole.region);
        CRUCIBLE_TEST_ASSERT(kTest, forwards.regions <= whole.regions && forwards.later_regions + 1 >= kLaterForwards);
        lost_regions += whole.regions - forwards.regions;
    }
    ::fixy::report(::fixy::Sink::Out, "  {} runs with forwards, {} lost regions\n", runs, lost_regions);
    CRUCIBLE_TEST_ASSERT(kTest, runs > kForwards && lost_regions >= kForwards);
    ::fixy::check::pass(kTest, "  test_one_refusal_between_forwards: PASSED\n");
}

// The host refuses each large request of the drain stage, and it gives the small ones.  So the stage takes the ring in
// smaller batches, no flush ends before its time, and no region gets lost.  The stage waits in its first request until the
// ring holds the whole run, so the first batches ask for too much.
void test_a_refused_large_batch_goes_in_parts() {
    constexpr std::uint64_t kGiven = 64 * sizeof(TraceRing::Entry);
    Region const expected = expected_region(kLarge);
    Intake const intake =
        run_intake(expected, kLarge, Asker::the_drain_stage, 1, UINT64_MAX, kGiven, Pace::behind_a_held_stage);
    CRUCIBLE_TEST_ASSERT(kTest, intake.refused_requests >= 2 && intake.refused_flushes == 0);
    CRUCIBLE_TEST_ASSERT(kTest, intake.regions == kMarked - 1 && intake.later_regions == kLaterMarked);
    ::fixy::check::pass(kTest, "  test_a_refused_large_batch_goes_in_parts: PASSED\n");
}

// A drain stage with no memory.  Each flush gives no_memory, and it does not wait for the memory.  With no flush the stage
// sleeps before each try, so it makes no more requests than sleeps.  When the host has memory again, each op that the
// program recorded gives its region.
void test_a_drain_stage_with_no_memory_rests() {
    constexpr std::uint32_t kFlushes = 2000;
    constexpr std::uint32_t kRests = 10;
    Region const expected = expected_region(kSmall);
    with_pipeline([&expected](BackgroundThread const& bt, TraceRig& rig, Watch& watch, auto stopped) noexcept {
        auto running = std::move(stopped).start(startup());
        plant(Asker::the_drain_stage, 1, UINT64_MAX);
        for (std::uint32_t iteration = 0; iteration < kMarked; ++iteration)
            record_marked(bt, rig, kSmall);
        record_marked(bt, rig, kHead);
        for (std::uint32_t flush = 0; flush < kFlushes; ++flush)
            CRUCIBLE_TEST_ASSERT(kTest, is_refused(bt.flush(kTest)));
        std::uint64_t const requests_before = plan.requests.load_acquire();
        CRUCIBLE_TEST_ASSERT(kTest, requests_before >= kFlushes);
        std::uint32_t const rests_before = bt.drain_rests(kTest.cap().nondet);
        while (bt.drain_rests(kTest.cap().nondet) - rests_before < kRests)
            pause_a_moment();
        std::uint64_t const requests = plan.requests.load_acquire() - requests_before;
        std::uint32_t const rests = bt.drain_rests(kTest.cap().nondet) - rests_before;
        // The first request of a turn is the message, and the stage then asks for nothing else.
        CRUCIBLE_TEST_ASSERT(kTest, requests <= std::uint64_t{rests} + 2);
        static_cast<void>(lift());
        CRUCIBLE_TEST_ASSERT(kTest, flush_to_the_end(bt) <= 1);
        CRUCIBLE_TEST_ASSERT(kTest, watch.publications == kMarked - 1);
        CRUCIBLE_TEST_ASSERT(
            kTest, watch.last.is_some_and([&expected](Region const& last) noexcept { return last == expected; }));
        static_cast<void>(std::move(running).stop());
    });
    ::fixy::check::pass(kTest, "  test_a_drain_stage_with_no_memory_rests: PASSED\n");
}

// A detect stage with no memory takes each batch in, and it holds nothing of it.  Its marker gets no message, so each flush
// gives no_memory.  When the host has memory again, the count of each op goes on and a later iteration gives its region.
void test_a_detect_stage_with_no_memory_goes_on() {
    constexpr std::uint32_t kIterations = 1000;
    constexpr std::uint32_t kFlushes = 200;
    Region const expected = expected_region(kSmall);
    with_pipeline([&expected](BackgroundThread const& bt, TraceRig& rig, Watch& watch, auto stopped) noexcept {
        auto running = std::move(stopped).start(startup());
        plant(Asker::the_detect_stage, 1, UINT64_MAX);
        for (std::uint32_t iteration = 0; iteration < kIterations; ++iteration)
            record_marked(bt, rig, kSmall);
        for (std::uint32_t flush = 0; flush < kFlushes; ++flush)
            CRUCIBLE_TEST_ASSERT(kTest, is_refused(bt.flush(kTest)));
        static_cast<void>(lift());
        CRUCIBLE_TEST_ASSERT(kTest, flush_to_the_end(bt) <= 1);
        CRUCIBLE_TEST_ASSERT(kTest, watch.publications == 0);
        for (std::uint32_t iteration = 0; iteration < kLaterMarked; ++iteration)
            record_marked(bt, rig, kSmall);
        record_marked(bt, rig, kHead);
        CRUCIBLE_TEST_ASSERT(kTest, flush_to_the_end(bt) == 0);
        CRUCIBLE_TEST_ASSERT(kTest, watch.publications == kLaterMarked - 1);
        CRUCIBLE_TEST_ASSERT(
            kTest, watch.last.is_some_and([&expected](Region const& last) noexcept { return last == expected; }));
        static_cast<void>(std::move(running).stop());
    });
    ::fixy::check::pass(kTest, "  test_a_detect_stage_with_no_memory_goes_on: PASSED\n");
}

// A stop comes while the drain stage or the detect stage has no memory.  The ops stay in the ring, or their count stays in
// the detect stage, and the next run of the pipeline takes them.  So a flush of that run ends.
void test_a_stop_with_no_memory_loses_no_count() {
    Region const expected = expected_region(kSmall);
    for (Asker const asker : ::fixy::FixedArray<Asker, 2>{Asker::the_drain_stage, Asker::the_detect_stage}) {
        with_pipeline([&expected, asker](BackgroundThread const& bt, TraceRig& rig, Watch& watch,
                                         auto stopped) noexcept {
            auto running = std::move(stopped).start(startup());
            plant(asker, 1, UINT64_MAX);
            for (std::uint32_t iteration = 0; iteration < kMarked; ++iteration)
                record_marked(bt, rig, kSmall);
            CRUCIBLE_TEST_ASSERT(kTest, is_refused(bt.flush(kTest)));
            auto after = std::move(running).stop();
            static_cast<void>(lift());
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_err_and([](crucible::FlushRefusal why) noexcept {
                return why == crucible::FlushRefusal::pipeline_stopped;
            }));
            auto again = std::move(after).start(startup());
            CRUCIBLE_TEST_ASSERT(kTest, flush_to_the_end(bt) == 0);
            for (std::uint32_t iteration = 0; iteration < kLaterMarked; ++iteration)
                record_marked(bt, rig, kSmall);
            record_marked(bt, rig, kHead);
            CRUCIBLE_TEST_ASSERT(kTest, flush_to_the_end(bt) == 0);
            // The drain stage lost no op, so only the first iteration of the stream gives no region.
            CRUCIBLE_TEST_ASSERT(
                kTest, watch.publications
                           == (asker == Asker::the_drain_stage ? kMarked + kLaterMarked - 1 : kLaterMarked - 1));
            CRUCIBLE_TEST_ASSERT(
                kTest, watch.last.is_some_and([&expected](Region const& last) noexcept { return last == expected; }));
            static_cast<void>(std::move(again).stop());
        });
    }
    ::fixy::check::pass(kTest, "  test_a_stop_with_no_memory_loses_no_count: PASSED\n");
}

// Ten minutes, which no wait of the test reaches.
[[nodiscard]] ::fixy::futex::Deadline far_deadline() noexcept {
    return ::fixy::futex::Deadline::from_now(kTest.cap().nondet, std::uint64_t{600} * 1000000000)
        .expect("the host gives the time");
}

// A program at a full ring waits for the slots of the drain stage.  When that stage gets no memory, the wait ends and tells
// it.  With memory again, the wait ends with room.
void test_a_wait_for_room_ends_at_a_refusal() {
    with_pipeline([](BackgroundThread const& bt, TraceRig& rig, Watch& /*watch*/, auto stopped) noexcept {
        auto running = std::move(stopped).start(startup());
        plant(Asker::the_drain_stage, 1, UINT64_MAX);
        while (rig.has_room())
            record_ops(rig, 0, 1);
        for (std::uint32_t wait = 0; wait < 100; ++wait)
            CRUCIBLE_TEST_ASSERT(kTest, bt.wait_for_room(startup(), crucible::FullBuffer::trace_ring, 0, far_deadline())
                                            == crucible::RoomEnd::no_memory);
        static_cast<void>(lift());
        std::uint32_t refused_waits = 0;
        while (bt.wait_for_room(startup(), crucible::FullBuffer::trace_ring, 0, far_deadline())
               != crucible::RoomEnd::has_room)
            ++refused_waits;
        CRUCIBLE_TEST_ASSERT(kTest, refused_waits <= 1 && rig.has_room());
        CRUCIBLE_TEST_ASSERT(kTest, flush_to_the_end(bt) == 0);
        static_cast<void>(std::move(running).stop());
    });
    ::fixy::check::pass(kTest, "  test_a_wait_for_room_ends_at_a_refusal: PASSED\n");
}

// A program whose drain stage has no memory fills the ring, and then it pauses one time.  The recording goes on without the
// later ops, and no later op pauses the program while the stage gives no slot back.  With memory again, the Vigil
// records.
void test_a_program_goes_on_with_no_memory() {
    constexpr std::uint32_t kPastTheRing = 1000;
    crucible::Vigil vigil = crucible::mint_vigil(startup(), crucible::Vigil::Config{});
    OpRow const row = row_of(0);
    auto const record = [&vigil, &row]() noexcept {
        return crucible::test::with_synthetic_op(
            row.entry, row.records, row.record_count(),
            [&vigil](crucible::ValidatedOp const& valid) noexcept { return vigil.record_op(valid); });
    };
    plant(Asker::the_drain_stage, 1, UINT64_MAX);
    for (std::uint32_t op = 0; op < TraceRing::CAPACITY; ++op)
        CRUCIBLE_TEST_ASSERT(kTest, record());
    for (std::uint32_t op = 0; op < kPastTheRing; ++op)
        CRUCIBLE_TEST_ASSERT(kTest, !record());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.ring_drops() == kPastTheRing && vigil.record_pauses().count == 1);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.record_pauses().limited == 0 && is_refused(vigil.flush(kTest)));
    static_cast<void>(lift());
    while (!vigil.flush(kTest).is_ok()) {}
    CRUCIBLE_TEST_ASSERT(kTest, record() && vigil.record_pauses().count == 1);
    ::fixy::check::pass(kTest, "  test_a_program_goes_on_with_no_memory: PASSED\n");
}

}  // namespace

int main() {
    test_one_refusal_of_the_intake();
    test_one_refusal_between_forwards();
    test_a_refused_large_batch_goes_in_parts();
    test_a_drain_stage_with_no_memory_rests();
    test_a_detect_stage_with_no_memory_goes_on();
    test_a_stop_with_no_memory_loses_no_count();
    test_a_wait_for_room_ends_at_a_refusal();
    test_a_program_goes_on_with_no_memory();
    ::fixy::check::pass(kTest, "test_intake_refused_memory: all tests passed\n");
    return 0;
}
