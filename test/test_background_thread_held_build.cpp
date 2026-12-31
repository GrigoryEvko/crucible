// The pipeline takes ops while its build stage is held.
//
// The region callback runs on the publish stage.  It waits at a gate in the first
// region.  The messages of the batches after it fill the channel in front of the publish
// stage, and the build stage then waits at its push.  So the gate of the test holds the
// build stage, and no clock does.
//
// Each batch then has a commit marker that no stage takes.  With one message for each
// marker, 64 batches of one op fill the channel between the detect stage and the build
// stage, and the ring then refuses each op past its capacity.  The detect stage keeps one
// marker for all these batches (BgGraphCommit), so the channel has room for the works.
//
//   - Two programs lose no op while the build stage is held: iterations of 20,000 ops
//     and of 150,000 ops.
//   - Each region holds one whole iteration.  The count of the ops of each batch before
//     the cut of a region comes before the region, and that of the cut comes after it.
//     A flush returns after each region.
//   - The kept marker goes when the build stage took the last message, also when no
//     batch and no flush comes after it.
//   - A work with no room waits for the rows of the work before it (RowsInFlight).  A
//     work that a restart makes stale gives its rows back too.
//   - A stop ends a detect stage that keeps a marker, and the marker still counts.

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/RowsInFlight.h>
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
using crucible::MetaIndex;
using crucible::TraceRing;
using crucible::test::TraceRig;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr std::uint64_t kPollNanos = 100000;

// The families of the schema hashes: the loop that gives the first region, the ops that
// repeat never, and the program of the test.
constexpr std::uint64_t kFirstLoop = 0x1000000;
constexpr std::uint64_t kLoneOps = 0x2000000;
constexpr std::uint64_t kProgram = 0x3000000;
constexpr std::uint64_t kFamilyMask = 0xF000000;

constexpr std::uint64_t kFirstLoopPeriod = 8;
constexpr std::uint64_t kFirstLoopOps = 6 * kFirstLoopPeriod;
// The batches of one op.  Each of the three channels holds 64 messages, and each stage
// holds one more, so this count fills them all when each marker is a message.
constexpr std::uint64_t kLoneBatches = 256;
// The ops that the program records before it waits for the drain stage.
constexpr std::uint64_t kOpsOfATurn = 4096;
// The most looks of one wait for the drain stage.  A drain that waits for room takes no
// op more, so such a wait ends here, and the test then counts the refused ops.
constexpr std::uint32_t kMostLooks = 100000;

void pause_a_moment() noexcept {
    static_cast<void>(::fixy::time::mint_bounded_sleep<kPollNanos>(kTest).sleep_for(kPollNanos));
}

// The gate of the region callback, and what the callback saw.  The publish stage writes
// the plain counts, and the test reads them after the join.
class Gate final {
public:
    explicit Gate(std::uint64_t period) noexcept : period_{period} {}
    Gate(Gate const&) = delete("the callback of one thread names one gate");
    Gate& operator=(Gate const&) = delete("the callback of one thread names one gate");

    void on_region_ready(crucible::MakeRegionCtx const& /*ctx*/, BackgroundThread::PublishStage const& /*stage*/,
                         BackgroundThread::PublishedRegion const& ready) noexcept {
        BackgroundThread const& bt =
            *::fixy::Option<::fixy::Ref<BackgroundThread const>>{thread_}.expect("the test sets the thread first");
        if (!is_held.load_acquire()) {
            is_held.store_release(true);
            while (!is_open.load_acquire())
                pause_a_moment();
        }
        crucible::DagRef<crucible::RegionNode const> const region = ready.region;
        if ((region->op_at(0).schema_hash.raw() & kFamilyMask) != kProgram) return;
        // The callsite hash of an op is its position in the stream.
        std::uint64_t const first = region->op_at(0).callsite_hash.raw();
        std::uint64_t place = 0;
        bool is_whole = region->ops.view().size() == period_;
        for (crucible::TraceEntry const& op : region->ops.view())
            is_whole = is_whole && op.callsite_hash.raw() == first + place++;
        if (!is_whole) ++torn_regions;
        // The batch of the cut holds at most BATCH_SIZE ops, up to K ops past the region.
        std::uint64_t const end = first + period_;
        std::uint64_t const counted = bt.total_processed.load_acquire();
        if (counted + BackgroundThread::BATCH_SIZE < end) ++late_counts;
        if (counted >= end + crucible::IterationDetector::K) ++early_counts;
        static_cast<void>(regions.fetch_add_acq_rel(1));
    }

    void name_thread(BackgroundThread const& bt) noexcept {
        thread_ = ::fixy::some(::fixy::erase_brand(::fixy::to(bt)));
    }

    // Requires that each region was one whole iteration with the counts at their places.
    void require_whole_regions() const {
        CRUCIBLE_TEST_ASSERT(kTest, torn_regions == 0 && "a region is not one iteration of the program");
        CRUCIBLE_TEST_ASSERT(kTest, late_counts == 0 && "the ops before a cut counted after its region");
        CRUCIBLE_TEST_ASSERT(kTest, early_counts == 0 && "the ops of a cut counted before its region");
    }

    alignas(64)::fixy::Atomic<bool> is_held{false};
    alignas(64)::fixy::Atomic<bool> is_open{false};
    // The regions of the program.
    alignas(64)::fixy::Atomic<std::uint64_t> regions{0u};
    std::uint64_t torn_regions = 0;
    std::uint64_t late_counts = 0;
    std::uint64_t early_counts = 0;

private:
    ::fixy::Option<::fixy::Ref<BackgroundThread const>> thread_{::fixy::none};
    std::uint64_t period_ = 0;
};

// The producer of a test: it records ops and waits for the drain stage.
class Recorder final {
public:
    Recorder(TraceRig& rig, BackgroundThread const& bt) noexcept
        : rig_{::fixy::erase_brand(::fixy::to(rig))}, bt_{::fixy::erase_brand(::fixy::to(bt))} {}

    // Records one op.  The ring can refuse it.
    void record(std::uint64_t schema) noexcept {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{schema};
        if (!rig_->append_entry(entry, MetaIndex::none(), {}, crucible::CallsiteHash{rig_->ring_total_produced()}))
            ++refused_;
    }

    // Asks the drain stage for the ops of the ring, and waits until it took them.  After
    // a wait that found no end, a call waits no more.
    void wait_for_drain() noexcept {
        bt_->ask_drain_at_gap();
        for (std::uint32_t look = 0; !is_stuck_ && rig_->ring_size().peek() != 0; ++look) {
            pause_a_moment();
            is_stuck_ = look == kMostLooks;
        }
    }

    // Records ops of the loop of period ops, and waits for the drain stage at each turn.
    void record_program(std::uint64_t period, std::uint64_t ops) noexcept {
        for (std::uint64_t op = 0; op < ops; ++op) {
            record(kProgram + op % period);
            if (op % kOpsOfATurn == kOpsOfATurn - 1) wait_for_drain();
        }
    }

    // Records the loop that gives the first region, waits until the gate holds it, and
    // then records batches of one op until the build stage is held.
    void hold_the_build_stage(Gate const& gate) noexcept {
        for (std::uint64_t op = 0; op < kFirstLoopOps; ++op)
            record(kFirstLoop + op % kFirstLoopPeriod);
        while (!gate.is_held.load_acquire())
            pause_a_moment();
        for (std::uint64_t op = 0; op < kLoneBatches; ++op) {
            record(kLoneOps + op);
            wait_for_drain();
        }
    }

    [[nodiscard]] std::uint64_t refused() const noexcept { return refused_; }

private:
    ::fixy::Ref<TraceRig> rig_;
    ::fixy::Ref<BackgroundThread const> bt_;
    std::uint64_t refused_ = 0;
    bool is_stuck_ = false;
};

// Runs body(rig, bt, stopped) with a thread whose region callback is the gate.
template <class Body>
void with_gate(Gate& gate, Body const& body) {
    BackgroundThread::RegionReadyCall const on_ready =
        BackgroundThread::RegionReadyCall::bind<&Gate::on_region_ready>(gate);
    TraceRig rig{};
    crucible::with_background_thread(eff::testing::test().alloc, rig.ring_side(), rig.log_side(),
                                     {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready)))},
                                     [&rig, &gate, &body](BackgroundThread const& bt, auto stopped) noexcept {
                                         gate.name_thread(bt);
                                         body(rig, bt, std::move(stopped));
                                     });
}

// A program of ops ops in iterations of period ops loses no op while the build stage is
// held, and the pipeline then gives the regions.
void test_a_held_build_stage_refuses_no_op(std::uint64_t period, std::uint64_t ops, std::uint64_t least_regions) {
    static_assert(kLoneBatches > 3 * 64 + 4);
    CRUCIBLE_TEST_ASSERT(kTest, ops > TraceRing::CAPACITY + kLoneBatches);
    Gate gate{period};
    with_gate(gate, [&gate, period, ops](TraceRig& rig, BackgroundThread const& bt, auto stopped) noexcept {
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        Recorder recorder{rig, bt};
        recorder.hold_the_build_stage(gate);
        recorder.record_program(period, ops);
        ::fixy::report(::fixy::Sink::Out, "  {} ops in iterations of {}: {} refused\n", ops, period,
                       recorder.refused());
        gate.is_open.store_release(true);
        CRUCIBLE_TEST_ASSERT(kTest, recorder.refused() == 0 && "the ring refused ops while the build stage was held");
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        std::uint64_t const at_the_flush = gate.regions.load_acquire();
        static_cast<void>(std::move(running).stop());
        CRUCIBLE_TEST_ASSERT(kTest, gate.regions.load_acquire() == at_the_flush && "a region came after the flush");
    });
    CRUCIBLE_TEST_ASSERT(kTest, gate.regions.load_acquire() >= least_regions);
    gate.require_whole_regions();
    ::fixy::check::pass(kTest, "  test_a_held_build_stage_refuses_no_op: PASSED\n");
}

// The iterations of the next two tests: two of them have no room together.
constexpr std::uint64_t kWidePeriod = 60000;
using Rows = crucible::RowsInFlight<BackgroundThread::DetectStage, BackgroundThread::BuildStage>;
static_assert(kWidePeriod <= Rows::kSharedRows && 2 * kWidePeriod > Rows::kSharedRows);

// Records three iterations and the ops that cut the third one.  The first two cuts come
// after two iterations and after three, so the second work waits for the first one.
void record_two_wide_works(Recorder& recorder) noexcept {
    recorder.record_program(kWidePeriod, 3 * kWidePeriod);
    for (std::uint64_t op = 0; op < 2 * crucible::IterationDetector::K; ++op)
        recorder.record(kProgram + op);
}

// Waits until the pipeline counted each op, with no flush.  A flush asks the drain stage for a
// batch, and that batch wakes the detect stage, so it would hide a wake that is lost.
void wait_for_each_count(TraceRig const& rig, BackgroundThread const& bt) noexcept {
    while (bt.total_processed.load_acquire() < rig.ring_total_produced())
        pause_a_moment();
}

// After the last batch, only the build stage can wake the detect stage, which sleeps with a
// kept marker.  It does that when it takes the last message.
void test_a_kept_marker_goes_after_the_last_message() {
    Gate gate{kFirstLoopPeriod};
    with_gate(gate, [&gate](TraceRig& rig, BackgroundThread const& bt, auto stopped) noexcept {
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        Recorder recorder{rig, bt};
        recorder.hold_the_build_stage(gate);
        gate.is_open.store_release(true);
        wait_for_each_count(rig, bt);
        CRUCIBLE_TEST_ASSERT(kTest, recorder.refused() == 0);
        static_cast<void>(std::move(running).stop());
    });
    ::fixy::check::pass(kTest, "  test_a_kept_marker_goes_after_the_last_message: PASSED\n");
}

// The work with no room goes when the build stage gives the rows of the first one back.
void test_a_work_with_no_room_goes_later() {
    Gate gate{kWidePeriod};
    with_gate(gate, [&gate](TraceRig& rig, BackgroundThread const& bt, auto stopped) noexcept {
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        Recorder recorder{rig, bt};
        recorder.hold_the_build_stage(gate);
        record_two_wide_works(recorder);
        recorder.wait_for_drain();
        gate.is_open.store_release(true);
        wait_for_each_count(rig, bt);
        CRUCIBLE_TEST_ASSERT(kTest, recorder.refused() == 0);
        static_cast<void>(std::move(running).stop());
    });
    CRUCIBLE_TEST_ASSERT(kTest, gate.regions.load_acquire() == 2);
    gate.require_whole_regions();
    ::fixy::check::pass(kTest, "  test_a_work_with_no_room_goes_later: PASSED\n");
}

// A restart makes the two works stale.  The build stage skips them, their markers still
// count, and the program after the restart gives regions.  With the rows of a stale work
// lost, the next work would wait with no end.
void test_a_stale_work_gives_its_rows_back() {
    Gate gate{kWidePeriod};
    with_gate(gate, [&gate](TraceRig& rig, BackgroundThread const& bt, auto stopped) noexcept {
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        Recorder recorder{rig, bt};
        recorder.hold_the_build_stage(gate);
        record_two_wide_works(recorder);
        bt.request_restart(rig.ring_total_produced(), crucible::SchemaHash{kLoneOps}, crucible::ShapeHash{});
        gate.is_open.store_release(true);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, gate.regions.load_acquire() == 0 && "a stale work gave a region");

        record_two_wide_works(recorder);
        CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, recorder.refused() == 0);
        static_cast<void>(std::move(running).stop());
    });
    CRUCIBLE_TEST_ASSERT(kTest, gate.regions.load_acquire() == 2);
    gate.require_whole_regions();
    ::fixy::check::pass(kTest, "  test_a_stale_work_gives_its_rows_back: PASSED\n");
}

// The stop comes while the detect stage keeps a marker and sleeps, and the gate opens after
// it.  The stop ends the stage, and the kept marker counts each op.
void test_a_stop_counts_the_kept_marker() {
    Gate gate{kFirstLoopPeriod};
    with_gate(gate, [&gate](TraceRig& rig, BackgroundThread const& bt, auto stopped) noexcept {
        eff::cap::Nondet const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(kTest);
        auto running = std::move(stopped).start(::fixy::InitLoadCtx{eff::testing::init()});
        Recorder recorder{rig, bt};
        recorder.hold_the_build_stage(gate);
        while (bt.detect_sleeps(nondet) == 0)
            pause_a_moment();
        CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() < rig.ring_total_produced());
        bt.signal_stop();
        gate.is_open.store_release(true);
        static_cast<void>(std::move(running).stop());
        CRUCIBLE_TEST_ASSERT(kTest, recorder.refused() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == rig.ring_total_produced());
    });
    ::fixy::check::pass(kTest, "  test_a_stop_counts_the_kept_marker: PASSED\n");
}

}  // namespace

int main() {
    test_a_held_build_stage_refuses_no_op(20000, 100000, 2);
    test_a_held_build_stage_refuses_no_op(150000, 301000, 1);
    test_a_kept_marker_goes_after_the_last_message();
    test_a_work_with_no_room_goes_later();
    test_a_stale_work_gives_its_rows_back();
    test_a_stop_counts_the_kept_marker();
    ::fixy::check::pass(kTest, "test_background_thread_held_build: 5 groups, all passed\n");
    return 0;
}
