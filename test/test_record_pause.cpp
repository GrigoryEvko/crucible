// A program that finds a full buffer of the recording waits for room, and no op is lost
// (BackgroundThread::wait_for_room and Vigil::record_op).
//
// A gate holds the publish stage in the callback of the first region.  So the pipeline stops, and a
// buffer fills: the trace ring, the records of the metadata log or its tails, as the ops of the program
// decide.  The gate opens when the program is about to wait.  So each program meets a full buffer in each
// run, on a host of any speed.
//
// Each iteration is equal to the one before it, so each of them gives a work.  An op that the recording
// lost would leave a gap, and the iterations beside it would give none.

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MetaLog.h>
#include <crucible/RecordPauses.h>
#include <crucible/ScalarTail.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Process.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>

#include "test_harness.h"
#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

namespace fp = ::fixy::process;
using crucible::BackgroundThread;
using crucible::FullBuffer;
using crucible::IterationDetector;
using crucible::IterationRoom;
using crucible::MetaIndex;
using crucible::MetaLog;
using crucible::RecordAnswer;
using crucible::RecordPauses;
using crucible::RoomEnd;
using crucible::ScalarTail;
using crucible::TensorMeta;
using crucible::TraceRing;
using crucible::ValidatedOp;
using crucible::Vigil;
using crucible::test::TraceRig;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::cap::Nondet kNondet = ::foundation::effects::testing::test().nondet;

// A wait that comes near this time lost its wake, and the test then fails.
constexpr uint64_t kLongTime = uint64_t{60} * 1000000000;
constexpr fp::WaitLimit kLimit{std::uint32_t{20000}};

[[nodiscard]] ::fixy::InitLoadCtx startup() noexcept {
    return ::fixy::InitLoadCtx{::foundation::effects::testing::init()};
}

[[nodiscard]] ::fixy::futex::Deadline deadline_after(uint64_t nanos) noexcept {
    return ::fixy::futex::Deadline::from_now(kNondet, nanos).expect("the host gives the time");
}

// The smallest log.
constexpr ::fixy::ByteCount kSmallBudget{MetaLog::MIN_CAPACITY * sizeof(TensorMeta)};

using MostRecords = ::fixy::FixedArray<TensorMeta, crucible::kStackRecords>;

// Records of one shape with no data address.
[[nodiscard]] MostRecords make_records() noexcept {
    const ::fixy::FixedArray<crucible::TensorDim, 1> sizes{crucible::tensor_dim(4)};
    TensorMeta meta{};
    meta.set_shape(crucible::contiguous_tensor_shape(crucible::TensorSizes{sizes.view()}).expect("a shape of rank 1"));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.layout = crucible::Layout::Strided;
    MostRecords records{};
    for (const auto place : records.indices())
        records.set(place, meta);
    return records;
}

// A program whose ops fill one buffer before the others.
struct Program final {
    FullBuffer fills = FullBuffer::trace_ring;
    uint16_t inputs = 0;
    uint16_t outputs = 0;
    bool has_tails = false;
    uint32_t ops_of_iteration = 0;
    uint32_t iterations = 0;
};

// The most times that a program runs its iterations until it meets a full buffer.  A drain stage that gets
// little time takes BATCH_SIZE ops at each pop, and the channels then hold more ops in their messages.  Each
// of the three channels holds at most four laps of the ring, and 20 laps are more than that and the ring.
constexpr uint32_t kMostTurns = 4;

// The ops pass the ring and each channel behind it.
constexpr Program kFillsTheRing{
    .fills = FullBuffer::trace_ring, .ops_of_iteration = 4096, .iterations = 5 * TraceRing::CAPACITY / 4096};
// Two laps of the smallest log.
constexpr Program kFillsTheRecords{.fills = FullBuffer::log_records,
                                   .inputs = crucible::kStackRecords / 2,
                                   .outputs = crucible::kStackRecords / 2,
                                   .ops_of_iteration = 64,
                                   .iterations = 2 * MetaLog::MIN_CAPACITY / crucible::kStackRecords / 64};
// Two laps of the tails.  The drain stage takes the ops, and only the publish stage gives the tails back.
constexpr Program kFillsTheTails{.fills = FullBuffer::log_tails,
                                 .has_tails = true,
                                 .ops_of_iteration = 1024,
                                 .iterations = 2 * MetaLog::TAIL_CAPACITY / 1024};

// Holds the publish stage at the first region until the program is about to wait.
struct Gate final {
    ::fixy::Atomic<bool> is_open{false};
    ::fixy::Atomic<bool> holds_the_stage{false};
    void on_region_ready(crucible::MakeRegionCtx const&, BackgroundThread::PublishStage const&,
                         BackgroundThread::PublishedRegion const&) noexcept {
        holds_the_stage.store_release(true);
        while (!is_open.load_acquire())
            pause_a_moment();
    }
    static void pause_a_moment() noexcept {
        constexpr uint64_t kPollNanos = 100000;
        static_cast<void>(::fixy::time::mint_bounded_sleep<kPollNanos>(kTest).sleep_for(kPollNanos));
    }
};

// Runs body with a rig, its background thread and its gate.
template <class Body>
void with_gated_pipeline(Body const& body) {
    Gate gate{};
    const BackgroundThread::RegionReadyCall on_ready =
        BackgroundThread::RegionReadyCall::bind<&Gate::on_region_ready>(gate);
    TraceRig rig{MetaIndex{0}, kSmallBudget};
    crucible::with_background_thread(kTest.cap().alloc, rig.ring_side(), rig.log_side(),
                                     {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready)))},
                                     [&rig, &gate, &body](BackgroundThread const& bt, auto stopped) noexcept {
                                         body(rig, gate, bt, std::move(stopped));
                                     });
}

// The op of a program at a place of its iteration.
template <class Body>
decltype(auto) with_op(Program const& program, MostRecords const& records, uint32_t place, Body const& body) {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{0x100000 + uint64_t{place}};
    entry.shape_hash = crucible::ShapeHash{0x470};
    entry.num_inputs = program.inputs;
    entry.num_outputs = program.outputs;
    // The op keeps a copy of the whole array, which costs more than the record of an op with no records.
    const uint32_t count = uint32_t{program.inputs} + program.outputs;
    if (count == 0) return crucible::test::with_synthetic_op(entry, ::fixy::FixedArray<TensorMeta, 1>{}, 0, body);
    return crucible::test::with_synthetic_op(entry, records, count, body);
}

[[nodiscard]] ScalarTail tail_of(Program const& program) {
    ScalarTail tail{};
    if (program.has_tails) CRUCIBLE_TEST_ASSERT(kTest, tail.try_append(17, 5, crucible::ScalarType2::INT));
    return tail;
}

// Records the op, and waits at each full buffer.  Gives the count of the waits for the buffer that the
// program fills.  Only such a wait opens the gate.  The stages before the gate give the room of each other
// buffer back.
[[nodiscard]] uint32_t record_with_waits(Program const& program, TraceRig& rig, Gate& gate, BackgroundThread const& bt,
                                         ValidatedOp const& op, ScalarTail const& tail) {
    uint32_t waits = 0;
    const auto wait = [&](FullBuffer full) {
        if (full == program.fills) {
            ++waits;
            gate.is_open.store_release(true);
        }
        CRUCIBLE_TEST_ASSERT(kTest, bt.wait_for_room(startup(), full, uint32_t{program.inputs} + program.outputs,
                                                     deadline_after(kLongTime))
                                        == RoomEnd::has_room);
        return false;
    };
    while (!rig.try_record_op(op, tail).match([](::fixy::Unit) noexcept { return true; }, wait)) {}
    return waits;
}

void test_no_op_is_lost(Program const& program, ::fixy::TextView name) {
    with_gated_pipeline([&program, name](TraceRig& rig, Gate& gate, BackgroundThread const& bt, auto stopped) noexcept {
        auto running = std::move(stopped).start(startup());
        const MostRecords records = make_records();
        const ScalarTail tail = tail_of(program);
        uint32_t waits = 0;
        const auto run_ops = [&](uint32_t ops) {
            bt.note_mark(IterationDetector::MarkKind::iteration_entry, rig.ring_total_produced());
            for (uint32_t place = 0; place < ops; ++place)
                waits += with_op(program, records, place, [&](ValidatedOp const& op) {
                    return record_with_waits(program, rig, gate, bt, op, tail);
                });
        };
        uint32_t iterations = 0;
        while (iterations < program.iterations || (waits == 0 && iterations < kMostTurns * program.iterations)) {
            run_ops(program.ops_of_iteration);
            ++iterations;
        }
        run_ops(IterationDetector::K);
        CRUCIBLE_TEST_ASSERT(kTest, waits > 0 && "the program met no full buffer of its kind");
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        const uint64_t ops = uint64_t{iterations} * program.ops_of_iteration + IterationDetector::K;
        CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == ops);
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() + bt.works_repeated() == iterations - 1);
        CRUCIBLE_TEST_ASSERT(kTest, bt.boundary_sources.past_the_log() == 0);
        static_cast<void>(std::move(running).stop());
        ::fixy::check::pass(kTest, "  test_no_op_is_lost, {}: PASSED ({} waits)\n", name, waits);
    });
}

// Forwards of one op each, which are all equal, so each one after the first is an iteration.  The gate holds
// the pipeline, so the detect stage takes no mark, and the queue of the marks fills.  Each entry asks for
// room as a Vigil does.  No forward loses a mark, so each iteration gives a work.
void test_no_forward_is_lost() {
    constexpr uint32_t kForwards = 3000;
    constexpr IterationDetector::ModelNumber kModel{4};
    with_gated_pipeline([](TraceRig& rig, Gate& gate, BackgroundThread const& bt, auto stopped) noexcept {
        auto running = std::move(stopped).start(startup());
        uint32_t waits = 0;
        for (uint32_t forward = 0; forward < kForwards; ++forward) {
            if (!bt.has_mark_room()) {
                ++waits;
                gate.is_open.store_release(true);
                CRUCIBLE_TEST_ASSERT(
                    kTest, bt.wait_for_room(startup(), FullBuffer::forward_marks, 0, deadline_after(kLongTime))
                               == RoomEnd::has_room);
            }
            bt.note_mark(IterationDetector::MarkKind::forward_entry, rig.ring_total_produced());
            TraceRing::Entry entry{};
            entry.schema_hash = crucible::SchemaHash{0x600};
            entry.shape_hash = crucible::ShapeHash{0x470};
            CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry));
            bt.note_exit({.length = 1, .model = kModel, .is_whole = true, .use = {}}, rig.ring_total_produced());
        }
        // The flush covers the entry of the last forward, which counts each lost one before it, and its exit.
        gate.is_open.store_release(true);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, bt.lost_forwards() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, waits > 0 && "the queue of the marks did not fill");
        CRUCIBLE_TEST_ASSERT(kTest, bt.iterations_completed.get() == kForwards - 1);
        static_cast<void>(std::move(running).stop());
        CRUCIBLE_TEST_ASSERT(kTest, bt.works_built() + bt.works_repeated() == kForwards - 1);
        ::fixy::check::pass(kTest, "  test_no_forward_is_lost: PASSED ({} waits)\n", waits);
    });
}

// An iteration of the most records for each op.  The smallest log holds three of them and not four.
constexpr Program kThirdOfTheLog{.fills = FullBuffer::log_records,
                                 .inputs = crucible::kStackRecords / 2,
                                 .outputs = crucible::kStackRecords / 2,
                                 .ops_of_iteration = 300,
                                 .iterations = 16};
constexpr uint64_t kRecordsOfAThird = uint64_t{kThirdOfTheLog.ops_of_iteration} * crucible::kStackRecords;
constexpr BackgroundThread::BufferUse kSizeOfAThird{.ops = kThirdOfTheLog.ops_of_iteration,
                                                    .records = kRecordsOfAThird};
static_assert(3 * kRecordsOfAThird <= MetaLog::MIN_CAPACITY && 4 * kRecordsOfAThird > MetaLog::MIN_CAPACITY);

// Records one iteration of a third of the log with no wait.  A refused op fails the test, and the text names
// the buffer and its state.
void record_with_no_wait(MostRecords const& records, TraceRig& rig, BackgroundThread const& bt) {
    bt.note_mark(IterationDetector::MarkKind::iteration_entry, rig.ring_total_produced());
    for (uint32_t place = 0; place < kThirdOfTheLog.ops_of_iteration; ++place) {
        const RecordAnswer answer = with_op(kThirdOfTheLog, records, place, [&rig](ValidatedOp const& op) noexcept {
            return rig.try_record_op(op, ScalarTail{});
        });
        if (answer.is_err()) {
            const uint32_t full =
                answer.match([](::fixy::Unit) noexcept { return 0u; },
                             [](FullBuffer buffer) noexcept { return static_cast<uint32_t>(buffer); });
            ::fixy::report(::fixy::Sink::Err,
                           "buffer {} refused op {}: {} ops in the ring, {} of {} records in the log, {} of {} ops "
                           "processed\n",
                           full, place, rig.ring_size().peek(), rig.log_view()->size().peek(),
                           rig.log_view()->capacity(), bt.total_processed.load_acquire(), rig.ring_total_produced());
        }
        CRUCIBLE_TEST_ASSERT(kTest, answer.is_ok() && "a buffer refused an op of an iteration that it took");
    }
}

// A session that permits no pause asks before each iteration if the recording can take it.  The publish
// stage stands at the first region, so the log keeps the records after it, but the ring is empty each time.
// An iteration with its whole room loses no op, and the others stay out.
void test_a_full_log_takes_no_iteration() {
    with_gated_pipeline([](TraceRig& rig, Gate& gate, BackgroundThread const& bt, auto stopped) noexcept {
        auto running = std::move(stopped).start(startup());
        const MostRecords records = make_records();
        uint32_t taken = 0;
        for (uint32_t iteration = 0; iteration < kThirdOfTheLog.iterations; ++iteration) {
            while (rig.ring_size().peek() != 0)
                Gate::pause_a_moment();
            const IterationRoom room = bt.room_for_iteration(kSizeOfAThird);
            CRUCIBLE_TEST_ASSERT(kTest, room != IterationRoom::at_pace);
            if (room == IterationRoom::none) continue;
            ++taken;
            record_with_no_wait(records, rig, bt);
        }
        // The log holds three iterations.  The stages can give some records back before the first region, but
        // none after it.
        CRUCIBLE_TEST_ASSERT(kTest, taken >= 3 && taken < kThirdOfTheLog.iterations);
        gate.is_open.store_release(true);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        static_cast<void>(std::move(running).stop());
        ::fixy::check::pass(kTest, "  test_a_full_log_takes_no_iteration: PASSED\n");
    });
}

// The detect stage holds the first two iterations, because it finds the first boundary at an op of the third.  Then
// the stages stop, and the log takes the third one.  The stages are one iteration behind, and the log has no room
// for the next one.  So the answer must be none, also when the stages were fast up to then.  A program that
// repeats its iteration then finds its whole room each time that the stages are through with each op.
void test_the_room_of_an_iteration_holds() {
    with_gated_pipeline([](TraceRig& rig, Gate& gate, BackgroundThread const& bt, auto stopped) noexcept {
        gate.is_open.store_release(true);
        const MostRecords records = make_records();
        const auto record_one = [&rig, &bt, &records]() {
            CRUCIBLE_TEST_ASSERT(kTest, bt.room_for_iteration(kSizeOfAThird) == IterationRoom::whole);
            record_with_no_wait(records, rig, bt);
        };
        auto running = std::move(stopped).start(startup());
        record_one();
        record_one();
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        auto stopped_again = std::move(running).stop();
        record_one();
        CRUCIBLE_TEST_ASSERT(kTest, bt.room_for_iteration(kSizeOfAThird) == IterationRoom::none);

        // A larger iteration never finds its room, so it goes at the pace of the stages.  They are as many ops
        // behind as one iteration has.
        constexpr uint64_t kHalf = MetaLog::MIN_CAPACITY / 2;
        constexpr uint64_t kOps = kSizeOfAThird.ops;
        CRUCIBLE_TEST_ASSERT(kTest, bt.room_for_iteration({.ops = kOps, .records = kHalf}) == IterationRoom::at_pace);
        CRUCIBLE_TEST_ASSERT(kTest, bt.room_for_iteration({.ops = kOps - 1, .records = kHalf}) == IterationRoom::none);
        CRUCIBLE_TEST_ASSERT(kTest, bt.room_for_iteration({.ops = TraceRing::CAPACITY}) == IterationRoom::none);
        CRUCIBLE_TEST_ASSERT(kTest, bt.room_for_iteration({.ops = TraceRing::CAPACITY + 1}) == IterationRoom::at_pace);

        auto running_again = std::move(stopped_again).start(startup());
        for (uint32_t iteration = 0; iteration < kThirdOfTheLog.iterations; ++iteration) {
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            record_one();
        }
        static_cast<void>(std::move(running_again).stop());
        ::fixy::check::pass(kTest, "  test_the_room_of_an_iteration_holds: PASSED\n");
    });
}

// A forward ends after the pipeline is through with its op, and then come thousands of forwards with no
// recorded op.  Their marks can go over older ones, but not over the exit that the stage did not
// read.  No stage runs at first, so the exit stays unread for as long as the test needs.
void test_an_unread_exit_keeps_its_place() {
    constexpr uint32_t kForwards = 5000;
    constexpr IterationDetector::ModelNumber kModel{4};
    with_gated_pipeline([](TraceRig& rig, Gate& gate, BackgroundThread const& bt, auto stopped) noexcept {
        gate.is_open.store_release(true);
        auto running = std::move(stopped).start(startup());
        bt.note_mark(IterationDetector::MarkKind::forward_entry, rig.ring_total_produced());
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x600};
        entry.shape_hash = crucible::ShapeHash{0x470};
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry));
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        auto stopped_again = std::move(running).stop();

        const uint64_t end = rig.ring_total_produced();
        bt.note_exit({.length = 1, .model = kModel, .is_whole = true, .use = {}}, end);
        const auto run_forwards = [&bt, end]() noexcept {
            uint32_t forwards = 0;
            for (; forwards < kForwards && bt.has_mark_room(); ++forwards) {
                bt.note_mark(IterationDetector::MarkKind::forward_entry, end);
                bt.note_exit({.length = 0, .model = kModel, .is_whole = false, .use = {}}, end);
            }
            return forwards;
        };
        const uint32_t forwards = run_forwards();
        CRUCIBLE_TEST_ASSERT(kTest, forwards < kForwards && "the marks go over an exit that no stage read");

        // The stage reads the exit and no later mark.  Then each later mark finds a place.
        auto running_again = std::move(stopped_again).start(startup());
        CRUCIBLE_TEST_ASSERT(kTest, bt.wait_for_room(startup(), FullBuffer::forward_marks, 0, deadline_after(kLongTime))
                                        == RoomEnd::has_room);
        CRUCIBLE_TEST_ASSERT(kTest, run_forwards() == kForwards);
        static_cast<void>(std::move(running_again).stop());
        ::fixy::check::pass(kTest, "  test_an_unread_exit_keeps_its_place: PASSED ({} forwards)\n", forwards);
    });
}

// Forwards with no recorded op, such as the ones that a compiled region replays, leave marks that the detect
// stage takes only at a later op.  The pipeline is through with each op, so nobody waits for their room.
void test_a_forward_with_no_op_waits_for_nothing() {
    Vigil vigil = crucible::mint_vigil(startup(), Vigil::Config{});
    const MostRecords records = make_records();
    const auto record_one = [&vigil, &records]() {
        CRUCIBLE_TEST_ASSERT(kTest, with_op(Program{}, records, 0, [&vigil](ValidatedOp const& op) noexcept {
                                 (void)vigil.take_entry_marks(vigil.mint_producer_context());
                                 return vigil.record_op(op);
                             }));
    };
    record_one();
    CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
    for (uint32_t forward = 0; forward < 5000; ++forward) {
        vigil.mark_forward_entry(vigil.mint_producer_context(), IterationDetector::ModelNumber{1});
        (void)vigil.take_entry_marks(vigil.mint_producer_context());
        vigil.mark_forward_exit(vigil.mint_producer_context(), IterationDetector::ModelNumber{1},
                                crucible::ForwardExit::returned);
    }
    CRUCIBLE_TEST_ASSERT(kTest, vigil.record_pauses().count == 0);
    record_one();
    CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.lost_forwards() == 0);
    ::fixy::check::pass(kTest, "  test_a_forward_with_no_op_waits_for_nothing: PASSED\n");
}

// Fills the ring of a rig and gives the count of its ops.
uint64_t fill_the_ring(TraceRig& rig) {
    uint64_t ops = 0;
    while (true) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x900000 + ops};
        entry.shape_hash = crucible::ShapeHash{0x470};
        if (!rig.append_entry(entry)) return ops;
        ++ops;
    }
}

// With no pipeline, nobody gives room, so the wait ends at once.
void test_a_wait_with_no_pipeline_ends() {
    with_gated_pipeline([](TraceRig& rig, Gate& /*gate*/, BackgroundThread const& bt, auto stopped) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, fill_the_ring(rig) == TraceRing::CAPACITY);
        CRUCIBLE_TEST_ASSERT(kTest, bt.wait_for_room(startup(), FullBuffer::trace_ring, 0, deadline_after(kLongTime))
                                        == RoomEnd::no_pipeline);
        // The pipeline takes the ops, and then it stops.
        auto after = std::move(stopped).start(startup()).stop();
        static_cast<void>(after);
        CRUCIBLE_TEST_ASSERT(kTest, fill_the_ring(rig) > 0);
        CRUCIBLE_TEST_ASSERT(kTest, bt.wait_for_room(startup(), FullBuffer::trace_ring, 0, deadline_after(kLongTime))
                                        == RoomEnd::no_pipeline);
    });
    ::fixy::check::pass(kTest, "  test_a_wait_with_no_pipeline_ends: PASSED\n");
}

// A stop comes while the program is about to wait at a full ring.  The stages end their work, which gives
// some room, and then the pipeline ends.  So a later wait of the program has no room to come, and it ends with
// the pipeline, long before its deadline.
//
// The ops before the first wait tell nothing about the stop.  The ring and the channels behind it hold them, and
// these hold the more ops, the slower the program is (kMostTurns).
void test_a_wait_ends_with_the_pipeline() {
    constexpr uint32_t kMostHeld = kMostTurns * kFillsTheRing.iterations * kFillsTheRing.ops_of_iteration;
    with_gated_pipeline([](TraceRig& rig, Gate& gate, BackgroundThread const& bt, auto stopped) noexcept {
        auto running = std::move(stopped).start(startup());
        const MostRecords records = make_records();
        uint32_t waits = 0;
        uint32_t op_count = 0;
        uint32_t ops_at_the_stop = 0;
        RoomEnd end = RoomEnd::has_room;
        const auto wait = [&](FullBuffer full) {
            if (waits++ == 0) {
                ops_at_the_stop = op_count;
                bt.signal_stop();
                gate.is_open.store_release(true);
            }
            end = bt.wait_for_room(startup(), full, 0, deadline_after(kLongTime));
        };
        for (; end == RoomEnd::has_room; ++op_count) {
            CRUCIBLE_TEST_ASSERT(kTest, (waits > 0 || op_count < kMostHeld) && "the ring never fills at a closed gate");
            CRUCIBLE_TEST_ASSERT(kTest, (waits == 0 || op_count - ops_at_the_stop < 2 * TraceRing::CAPACITY)
                                            && "the pipeline takes ops after its stop");
            with_op(kFillsTheRing, records, op_count % kFillsTheRing.ops_of_iteration, [&](ValidatedOp const& op) {
                rig.try_record_op(op, ScalarTail{}).match([](::fixy::Unit) noexcept {}, wait);
            });
        }
        CRUCIBLE_TEST_ASSERT(kTest, end == RoomEnd::no_pipeline && waits > 0);
        static_cast<void>(std::move(running).stop());
    });
    ::fixy::check::pass(kTest, "  test_a_wait_ends_with_the_pipeline: PASSED\n");
}

// A child of a fork has no stage, so its wait ends at once, and its Vigil goes on without the op.
void test_a_child_of_a_fork_does_not_wait() {
    Vigil vigil = crucible::mint_vigil(startup(), Vigil::Config{});
    const auto fill = [&vigil]() noexcept {
        const MostRecords records = make_records();
        uint64_t taken = 0;
        while (with_op(Program{}, records, 0, [&vigil](ValidatedOp const& op) noexcept { return vigil.record_op(op); }))
            ++taken;
        CRUCIBLE_TEST_ASSERT(kTest, taken == TraceRing::CAPACITY);
        CRUCIBLE_TEST_ASSERT(kTest, vigil.ring_drops() == 1 && vigil.record_pauses().count == 0);
    };
    fp::ChildReport const report =
        fp::wait_within(fp::spawn_child(kTest, fill).expect("the test starts a child"), kLimit)
            .expect("the test waits for its child");
    if (!report.is_exit_with(0)) ::fixy::report(::fixy::Sink::Err, "the child wrote:\n{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(kTest, !report.is_ended_at_limit() && report.is_exit_with(0));
    ::fixy::check::pass(kTest, "  test_a_child_of_a_fork_does_not_wait: PASSED\n");
}

// A stage that does not move ends the wait at its deadline.  The same buffer has room when the stage moves
// again.
void test_a_wait_ends_at_its_deadline() {
    with_gated_pipeline([](TraceRig& rig, Gate& gate, BackgroundThread const& bt, auto stopped) noexcept {
        auto running = std::move(stopped).start(startup());
        const MostRecords records = make_records();
        const Program& program = kFillsTheRecords;
        const auto try_op = [&](uint32_t place) {
            return with_op(program, records, place,
                           [&rig](ValidatedOp const& op) { return rig.try_record_op(op, ScalarTail{}).is_ok(); });
        };
        // The gate holds the publish stage first.  Only then does no stage give records back.
        uint32_t ops = 0;
        for (; ops < 3 * program.ops_of_iteration; ++ops)
            CRUCIBLE_TEST_ASSERT(kTest, try_op(ops % program.ops_of_iteration));
        while (!gate.holds_the_stage.load_acquire())
            Gate::pause_a_moment();
        while (try_op(ops % program.ops_of_iteration))
            ++ops;
        const auto wait = [&bt, &program](uint64_t nanos) {
            return bt.wait_for_room(startup(), FullBuffer::log_records, uint32_t{program.inputs} + program.outputs,
                                    deadline_after(nanos));
        };
        const uint64_t room_before = bt.count_given_room();
        CRUCIBLE_TEST_ASSERT(kTest, wait(1000000) == RoomEnd::limit_passed);
        CRUCIBLE_TEST_ASSERT(kTest, wait(1000000) == RoomEnd::limit_passed);
        CRUCIBLE_TEST_ASSERT(kTest, !try_op(ops % program.ops_of_iteration));
        gate.is_open.store_release(true);
        CRUCIBLE_TEST_ASSERT(kTest, wait(kLongTime) == RoomEnd::has_room);
        CRUCIBLE_TEST_ASSERT(kTest, bt.count_given_room() != room_before);
        CRUCIBLE_TEST_ASSERT(kTest, try_op(ops % program.ops_of_iteration));
        static_cast<void>(std::move(running).stop());
    });
    ::fixy::check::pass(kTest, "  test_a_wait_ends_at_its_deadline: PASSED\n");
}

// The figures of the pauses, and the rule after a pause that ended at its limit: no wait until a stage moves.
void test_the_figures_of_the_pauses() {
    using Time = RecordPauses::Time;
    RecordPauses pauses{RecordPauses::kPresetLongest};
    CRUCIBLE_TEST_ASSERT(kTest, pauses.can_wait(0) && pauses.can_wait(5));
    pauses.note({.end = RoomEnd::has_room, .took = Time{30}}, 5);
    pauses.note({.end = RoomEnd::has_room, .took = Time{70}}, 6);
    pauses.note({.end = RoomEnd::limit_passed, .took = Time{40}}, 6);
    const RecordPauses::Figures figures = pauses.figures();
    CRUCIBLE_TEST_ASSERT(kTest, figures.count == 3 && figures.total == Time{140} && figures.longest == Time{70}
                                    && figures.limited == 1);
    CRUCIBLE_TEST_ASSERT(kTest, !pauses.can_wait(6) && pauses.can_wait(7));
    // A refusal of memory gives no room either, and it reached no limit.
    pauses.note({.end = RoomEnd::no_memory, .took = Time{10}}, 8);
    CRUCIBLE_TEST_ASSERT(kTest, !pauses.can_wait(8) && pauses.can_wait(9));
    CRUCIBLE_TEST_ASSERT(kTest, pauses.figures().count == 4 && pauses.figures().limited == 1);

    RecordPauses const none{Time{0}};
    CRUCIBLE_TEST_ASSERT(kTest, !none.can_wait(0));
    ::fixy::check::pass(kTest, "  test_the_figures_of_the_pauses: PASSED\n");
}

// A Vigil whose program is faster than its pipeline records each op.  The ops never occur again, so the
// detect stage holds as many of them as the log can spare.  It keeps room for one op with the most records, and
// each op of the program has so many.  So the stage lets ops go only after one fills the log, and the program
// meets the full log at any speed that a host gives.  The longest pause is the largest number, which a user can give to turn the limit
// off.  The deadline then lies past the last time of the clock, and the figures must still hold the time that
// the program slept.
void test_a_vigil_records_each_op() {
    constexpr uint32_t kOps = 3 * MetaLog::MIN_CAPACITY / crucible::kMaxOpRecords;
    constexpr uint64_t kOneHour = uint64_t{3600} * 1000000000;
    Vigil::Config config{};
    config.meta_log_budget = kSmallBudget;
    config.longest_pause = RecordPauses::Time{~uint64_t{0}};
    Vigil vigil = crucible::mint_vigil(startup(), std::move(config));
    const crucible::OpRecordBlock records{
        ::fixy::mint_heap_array<TensorMeta>(::foundation::effects::testing::test().alloc,
                                            ::fixy::HeapCount<TensorMeta>::constant<crucible::kMaxOpRecords>(),
                                            TensorMeta{}),
        0, crucible::kMaxOpRecords};
    for (uint32_t place = 0; place < kOps; ++place) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x100000 + uint64_t{place}};
        entry.shape_hash = crucible::ShapeHash{0x470};
        entry.num_inputs = crucible::kMaxOpInputs;
        entry.num_outputs = crucible::kMaxOpOutputs;
        auto const sealed = crucible::test::seal_entry(entry);
        const ValidatedOp op = crucible::mint_validated_op(crucible::test::certify_synthetic_entry(sealed), records)
                                   .expect("the entry counts the records of the block");
        CRUCIBLE_TEST_ASSERT(kTest, vigil.record_op(op));
    }
    CRUCIBLE_TEST_ASSERT(kTest, vigil.ring_drops() == 0 && vigil.meta_log_figures().refused_ops == 0);
    const RecordPauses::Figures pauses = vigil.record_pauses();
    CRUCIBLE_TEST_ASSERT(kTest, pauses.count > 0 && pauses.limited == 0);
    CRUCIBLE_TEST_ASSERT(kTest, pauses.longest.raw() <= pauses.total.raw() && pauses.total.raw() < kOneHour);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.meta_log_total_produced().raw() == uint64_t{kOps} * crucible::kMaxOpRecords);
    ::fixy::check::pass(kTest, "  test_a_vigil_records_each_op: PASSED ({} pauses)\n", vigil.record_pauses().count);
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_record_pause:\n");
    test_the_figures_of_the_pauses();
    test_a_child_of_a_fork_does_not_wait();
    test_no_op_is_lost(kFillsTheRing, "a full trace ring");
    test_no_op_is_lost(kFillsTheRecords, "a full log of records");
    test_no_op_is_lost(kFillsTheTails, "a full ring of tails");
    test_no_forward_is_lost();
    test_a_full_log_takes_no_iteration();
    test_the_room_of_an_iteration_holds();
    test_an_unread_exit_keeps_its_place();
    test_a_forward_with_no_op_waits_for_nothing();
    test_a_wait_with_no_pipeline_ends();
    test_a_wait_ends_with_the_pipeline();
    test_a_wait_ends_at_its_deadline();
    test_a_vigil_records_each_op();
    ::fixy::check::pass(kTest, "test_record_pause: all tests passed\n");
    return 0;
}
