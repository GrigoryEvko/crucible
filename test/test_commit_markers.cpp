// The commit markers that wait while the publish stage packs a region
// (crucible/CommitMarkers.h).
//
// The first tests drive the turn of the stage with a script in the place of the channel, so
// each marker, a region, the end of the stream and a reset come at a stated turn.  The stage
// must count the ops of each marker one time, after the publish of the region in front of it.
//
// The last tests run the pipeline over regions whose packing takes many steps.  A flush
// returns after the publish of each region that the detect stage cut, also when a reset or a
// stop comes while the stage packs.

#include <crucible/BackgroundThread.h>
#include <crucible/CommitMarkers.h>
#include <crucible/IterationDetector.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Aliases.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ChannelEnd.h>
#include <foundation/effects/Effect.h>

#include "test_harness.h"
#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

using crucible::BackgroundThread;
using crucible::BgGraphCommit;
using crucible::detail::KeptMarker;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The marker with a number, from 1.  Each count is different, so a marker that is lost, or that
// counts two times, changes the sum.  The look at the marks tells the number.
[[nodiscard]] constexpr BgGraphCommit marker_of(uint32_t number) noexcept {
    return BgGraphCommit{.looked_marks = number, .commit_count = number};
}

// The sum of the counts of the first markers.
[[nodiscard]] constexpr uint64_t count_of_first(uint32_t markers) noexcept {
    return uint64_t{markers} * (uint64_t{markers} + 1) / 2;
}

// A region of a script holds no graph.
struct ScriptRegion final {};
struct ScriptMessage final {
    ::fixy::OneOf<ScriptRegion, BgGraphCommit, crucible::RepeatedRegion> payload;
};
using Item = ::fixy::Box<ScriptMessage>;
using Received = ::fixy::concurrent::Received<Item>;

// The input of a script: some markers, then perhaps a region or an iteration that is equal to the
// region in hand, and more markers, and then the end of the stream, or an empty channel.
struct Script final {
    uint32_t markers_before = 0;
    bool has_region = false;
    bool is_repeated = false;
    uint32_t markers_after = 0;
    bool has_end = false;
};

class ScriptInput final {
public:
    explicit ScriptInput(Script const& script) noexcept : script_{script} {}

    template <class Ctx>
    [[nodiscard]] Received try_receive(Ctx const& /*ctx*/) noexcept {
        if (markers_ < script_.markers_before) return give_marker_();
        if (script_.has_region && !gave_region_) {
            gave_region_ = true;
            if (script_.is_repeated) {
                return Received{::fixy::mint_box<ScriptMessage>(kTest.cap().alloc,
                                                                ScriptMessage{.payload = crucible::RepeatedRegion{}})};
            }
            return Received{
                ::fixy::mint_box<ScriptMessage>(kTest.cap().alloc, ScriptMessage{.payload = ScriptRegion{}})};
        }
        if (markers_ < script_.markers_before + script_.markers_after) return give_marker_();
        if (script_.has_end) return Received{::fixy::concurrent::StreamEnded{}};
        return Received{::fixy::concurrent::RingEmpty{}};
    }

    // The markers that the stage took.
    [[nodiscard]] uint32_t taken_markers() const noexcept { return markers_; }

private:
    [[nodiscard]] Received give_marker_() noexcept {
        ++markers_;
        return Received{
            ::fixy::mint_box<ScriptMessage>(kTest.cap().alloc, ScriptMessage{.payload = marker_of(markers_)})};
    }

    Script script_;
    uint32_t markers_ = 0;
    bool gave_region_ = false;
};

// What the stage of a script did.
struct Ledger final {
    uint64_t processed = 0;
    uint32_t published = 0;
    uint32_t stale = 0;
    uint32_t turns = 0;
    bool is_ended = false;
};

// Runs the loop of the publish stage over a script, with a packing in hand at its start.  A packing
// takes a number of steps.  A reset comes before a step of the first packing, or never with none.
// Each count holds the ops of all markers that the stage took.
[[nodiscard]] Ledger run_script(Script const& script, uint32_t steps, ::fixy::Option<uint32_t> reset_before) {
    ScriptInput input{script};
    KeptMarker waiting{};
    ::fixy::Option<Received> stashed{};
    Ledger ledger{};
    uint32_t steps_left = steps;
    bool is_packing = true;

    auto const count = [&ledger, &input, &is_packing, &script](BgGraphCommit const& marker) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, !is_packing && "the ops of a marker wait for the publish of the region in hand");
        uint32_t const regions_before = input.taken_markers() > script.markers_before ? 2 : 1;
        CRUCIBLE_TEST_ASSERT(kTest, ledger.published + ledger.stale >= regions_before
                                        && "the ops of a marker wait for each region in front of it");
        ledger.processed += marker.commit_count;
        CRUCIBLE_TEST_ASSERT(kTest, ledger.processed == count_of_first(input.taken_markers()));
        CRUCIBLE_TEST_ASSERT(kTest, marker.looked_marks == input.taken_markers() && "the last look counts");
    };
    auto const pack_on = [&ledger, &steps_left, &is_packing, reset_before, steps]() noexcept {
        for (uint32_t const step : reset_before) {
            if (ledger.published + ledger.stale == 0 && steps - steps_left == step) {
                ++ledger.stale;
                is_packing = false;
                return false;
            }
        }
        if (--steps_left != 0) return true;
        ++ledger.published;
        is_packing = false;
        return false;
    };

    for (;;) {
        ++ledger.turns;
        if (is_packing) {
            static_cast<void>(crucible::detail::take_packing_turn(kTest, input, waiting, stashed, pack_on, count));
            continue;
        }
        Received received =
            stashed.is_some() ? stashed.take().expect("the test above found the stash") : input.try_receive(kTest);
        bool const goes_on = std::move(received).match(
            [&count, &ledger, &is_packing, &steps_left, steps](Item item) noexcept {
                item->payload.match(
                    [&is_packing, &steps_left, steps](ScriptRegion const&) noexcept {
                        is_packing = true;
                        steps_left = steps;
                    },
                    [&count](BgGraphCommit const& marker) noexcept { count(marker); },
                    // The region in front of it is published, so this publish takes no packing.
                    [&ledger](crucible::RepeatedRegion) noexcept { ++ledger.published; });
                return true;
            },
            [](::fixy::concurrent::RingEmpty) noexcept { return false; },
            [&ledger](::fixy::concurrent::StreamEnded) noexcept {
                ledger.is_ended = true;
                return false;
            });
        if (!goes_on) return ledger;
    }
}

// The counts of waiting markers around the ones that matter: none, one, one turn, one past a turn,
// and more than the channel holds.
constexpr ::fixy::FixedArray<uint32_t, 6> kWaiting{0U, 1U, 63U, 64U, 65U, 200U};
constexpr ::fixy::FixedArray<uint32_t, 3> kSteps{1U, 2U, 119U};

// The marker that the detect stage keeps counts the ops of each batch that joined, and it tells the
// last look at the marks.  A batch with no op makes a marker too, because the marker brings a floor
// and a look.
void test_a_kept_marker_counts_each_batch_one_time() {
    KeptMarker kept{};
    CRUCIBLE_TEST_ASSERT(kTest, kept.is_none() && kept.take().commit_count == 0 && kept.is_none());
    kept.join(BgGraphCommit{.looked_marks = 5});
    CRUCIBLE_TEST_ASSERT(kTest, !kept.is_none());
    BgGraphCommit const empty = kept.take();
    CRUCIBLE_TEST_ASSERT(kTest, empty.commit_count == 0 && empty.looked_marks == 5 && kept.is_none());
    uint64_t sent = 0;
    for (uint32_t batch = 1; batch <= 200; ++batch) {
        kept.join(marker_of(batch));
        if (batch % 7 != 0) continue;
        BgGraphCommit const marker = kept.take();
        CRUCIBLE_TEST_ASSERT(kTest, marker.looked_marks == batch);
        sent += marker.commit_count;
    }
    sent += kept.take().commit_count;
    CRUCIBLE_TEST_ASSERT(kTest, sent == count_of_first(200) && kept.is_none());
}

// Each marker counts one time, for each count of waiting markers and each length of a packing.
void test_the_count_is_right_after_each_marker() {
    for (uint32_t const waiting : kWaiting.view()) {
        for (uint32_t const steps : kSteps.view()) {
            Ledger const ledger = run_script(Script{.markers_before = waiting}, steps, ::fixy::none);
            CRUCIBLE_TEST_ASSERT(kTest, ledger.processed == count_of_first(waiting));
            CRUCIBLE_TEST_ASSERT(kTest, ledger.published == 1 && ledger.stale == 0 && !ledger.is_ended);
        }
    }
}

// With enough steps, the stage takes all markers of a long packing, and one count holds them.  So
// the build stage never waits for room behind the packing: a turn of a packing for each step, one
// turn that finds the channel empty, and no turn for a marker.
void test_a_long_packing_leaves_no_marker_in_the_channel() {
    Ledger const ledger = run_script(Script{.markers_before = 200}, 119, ::fixy::none);
    CRUCIBLE_TEST_ASSERT(kTest, ledger.turns == 119 + 1);
}

// A region that comes while the stage packs keeps its place: the markers before it count before its
// publish, and the markers after it count after the publish.
void test_a_region_keeps_its_place() {
    for (uint32_t const before : kWaiting.view()) {
        for (uint32_t const after : kWaiting.view()) {
            for (uint32_t const steps : kSteps.view()) {
                for (bool const is_repeated : ::fixy::FixedArray<bool, 2>{false, true}) {
                    Script const script{.markers_before = before,
                                        .has_region = true,
                                        .is_repeated = is_repeated,
                                        .markers_after = after};
                    Ledger const ledger = run_script(script, steps, ::fixy::none);
                    CRUCIBLE_TEST_ASSERT(kTest, ledger.published == 2);
                    CRUCIBLE_TEST_ASSERT(kTest, ledger.processed == count_of_first(before + after));
                }
            }
        }
    }
}

// A reset before any step ends the first packing with no publish.  The markers count, and the region
// after them gets its own packing.
void test_a_reset_between_two_steps_keeps_the_markers() {
    constexpr uint32_t kPackingSteps = 5;
    for (uint32_t const waiting : kWaiting.view()) {
        for (uint32_t step = 0; step < kPackingSteps; ++step) {
            Script const script{.markers_before = waiting, .has_region = true, .markers_after = waiting};
            Ledger const ledger = run_script(script, kPackingSteps, ::fixy::some(step));
            CRUCIBLE_TEST_ASSERT(kTest, ledger.stale == 1 && ledger.published == 1);
            CRUCIBLE_TEST_ASSERT(kTest, ledger.processed == count_of_first(2 * waiting));
        }
    }
}

// The end of the stream that comes while the stage packs waits for the publish and the markers.
void test_an_end_between_two_steps_waits_for_the_publish() {
    for (uint32_t const waiting : kWaiting.view()) {
        for (uint32_t const steps : kSteps.view()) {
            Script const script{.markers_before = waiting, .has_end = true};
            Ledger const ledger = run_script(script, steps, ::fixy::none);
            CRUCIBLE_TEST_ASSERT(kTest, ledger.is_ended && ledger.published == 1);
            CRUCIBLE_TEST_ASSERT(kTest, ledger.processed == count_of_first(waiting));
        }
    }
}

// The ops of one iteration.  The packing of its slots takes many steps in each build.
constexpr uint64_t kPeriod = 12000;
constexpr uint64_t kIterations = 6;

struct Published final {
    ::fixy::Atomic<uint32_t> regions{0U};
    // The publish stage writes it, and the test reads it after a flush.
    uint32_t regions_with_no_plan = 0;
    void on_region_ready(crucible::MakeRegionCtx const& /*ctx*/, BackgroundThread::PublishStage const& /*stage*/,
                         BackgroundThread::PublishedRegion const& ready) noexcept {
        regions_with_no_plan += ready.region->plan.is_none() ? 1U : 0U;
        static_cast<void>(regions.fetch_add_acq_rel(1U));
    }
};

// The two loops.  An iteration of the first one is equal to the one before it, so it gets no build
// (crucible/RegionBase.h).  In the second one each iteration has storages of another size, so each one
// gets a region.
enum class Loop : uint8_t {
    equal,
    changing,
};

// Records some ops of the loop, from the op first on.  Each op makes one tensor, which the next op reads.
// The program waits while the ring is full, so the ring refuses no op.
void record_ops(crucible::test::TraceRig& rig, uint64_t first, uint64_t count, Loop loop) {
    for (uint64_t op = first; op < first + count; ++op) {
        uint64_t const place = op % kPeriod;
        uint64_t const bytes = loop == Loop::equal ? 1 : op / kPeriod + 1;
        const auto record_at = [bytes](uint64_t storage) noexcept {
            crucible::TensorMeta meta = crucible::test::synthetic_meta(crucible::SyntheticAddress{storage << 24});
            meta.storage_nbytes = bytes;
            return meta;
        };
        ::fixy::FixedArray<crucible::TensorMeta, 2> const records{record_at(place == 0 ? 1 : place),
                                                                  record_at(place + 1)};
        crucible::TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x1000 + place};
        entry.shape_hash = crucible::ShapeHash{0x9000 + place};
        entry.num_inputs = 1;
        entry.num_outputs = 1;
        while (!rig.has_room())
            CRUCIBLE_SPIN_PAUSE;
        CRUCIBLE_TEST_ASSERT(kTest, crucible::test::with_synthetic_op(
                                        entry, records, 2, [&rig](crucible::ValidatedOp const& op_to_record) noexcept {
                                            return rig.record(op_to_record);
                                        }));
    }
}

// Records some whole iterations of the loop.
void record_iterations(crucible::test::TraceRig& rig, uint64_t iterations) {
    record_ops(rig, 0, iterations * kPeriod, Loop::changing);
}

// Runs the body with a running pipeline that counts its published regions.
template <class Body>
void with_counted_regions(Body const& body) {
    Published published{};
    BackgroundThread::RegionReadyCall const on_ready =
        BackgroundThread::RegionReadyCall::bind<&Published::on_region_ready>(published);
    crucible::test::TraceRig rig{};
    crucible::with_background_thread(
        kTest.cap().alloc, rig.ring_side(), rig.log_side(),
        {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready)))},
        [&body, &rig, &published](BackgroundThread const& bt, auto stopped) noexcept {
            body(rig, bt, published,
                 std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()}));
        });
}

// A flush returns after the publish of each region that the detect stage cut, and with each op
// counted.  A commit before the publish would let the flush return too early.
void test_a_flush_waits_for_each_region() {
    with_counted_regions(
        [](crucible::test::TraceRig& rig, BackgroundThread const& bt, Published& published, auto running) noexcept {
            for (uint64_t round = 0; round < kIterations; ++round) {
                record_iterations(rig, 1);
                CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                CRUCIBLE_TEST_ASSERT(kTest, published.regions.load_acquire() == bt.iterations_completed.get());
                CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == rig.ring_total_produced());
            }
            CRUCIBLE_TEST_ASSERT(kTest, published.regions.load_acquire() >= kIterations - 2);
            static_cast<void>(std::move(running).stop());
        });
}

// A reset while regions wait and the stage packs one.  The regions of the old ops end with no
// publish, and each op counts.
void test_a_reset_of_the_pipeline_counts_each_op() {
    with_counted_regions(
        [](crucible::test::TraceRig& rig, BackgroundThread const& bt, Published& published, auto running) noexcept {
            record_iterations(rig, kIterations);
            bt.request_restart(rig.ring_total_produced(), crucible::SchemaHash{0x77}, crucible::ShapeHash{0x78});
            record_iterations(rig, 1);
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == rig.ring_total_produced());
            CRUCIBLE_TEST_ASSERT(kTest, published.regions.load_acquire() <= bt.iterations_completed.get());
            static_cast<void>(std::move(running).stop());
        });
}

// A job that sets a mark while the stage packs a region, as a rollback does.  The region was cut before the
// mark, so its publish after the job would undo the rollback.  The stage reads the point of the mark before
// each step, so it drops the region in hand.  The build stage ends the region first, and each empty job
// runs between two messages or two steps, so the stage has the region in hand at the job of the mark.
// The count of the regions holds in each schedule.
//
// In the equal loop, the region that the stage dropped is the region of the next iterations too.  The
// stage keeps its packing, and each round goes on with it from the step before.  After the last mark, an
// iteration gives that region its publish.
void test_a_mark_of_a_job_drops_the_region_in_hand(Loop loop) {
    with_counted_regions(
        [loop](crucible::test::TraceRig& rig, BackgroundThread const& bt, Published& published, auto running) noexcept {
            const auto run_empty_job = [&running]() noexcept {
                running.run_on_publish_stage(
                    [](BackgroundThread::PublishStageView&, BackgroundThread::PublishStage const&) noexcept {});
            };
            const auto count_works = [&bt]() noexcept { return bt.works_built() + bt.works_repeated(); };
            uint64_t next = kPeriod + crucible::IterationDetector::K;
            record_ops(rig, 0, next, loop);
            for (uint64_t round = 0; round < kIterations; ++round) {
                uint64_t const works = count_works();
                record_ops(rig, next, kPeriod, loop);
                next += kPeriod;
                while (count_works() == works && bt.total_processed.load_acquire() < rig.ring_total_produced())
                    CRUCIBLE_SPIN_PAUSE;
                run_empty_job();
                run_empty_job();
                uint64_t const ops_before = rig.ring_total_produced();
                running.run_on_publish_stage(
                    [ops_before](BackgroundThread::PublishStageView& view,
                                 BackgroundThread::PublishStage const&) noexcept { view.request_mark(ops_before); });
                uint32_t const at_the_mark = published.regions.load_acquire();
                CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                CRUCIBLE_TEST_ASSERT(kTest, published.regions.load_acquire() == at_the_mark
                                                && "a region that was cut before the mark came after the job");
                CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == rig.ring_total_produced());
            }
            CRUCIBLE_TEST_ASSERT(kTest, count_works() >= kIterations - 1);
            CRUCIBLE_TEST_ASSERT(kTest, loop == Loop::changing || bt.works_built() == 1);
            uint32_t const before_the_last = published.regions.load_acquire();
            record_ops(rig, next, kPeriod, loop);
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, published.regions.load_acquire() == before_the_last + 1);
            CRUCIBLE_TEST_ASSERT(kTest, published.regions_with_no_plan == 0);
            static_cast<void>(std::move(running).stop());
        });
}

// A stop while the stage packs a region.  The end of the stream waits behind the regions and the
// markers, so the pipeline publishes each region that it cut, and each op that left the ring counts.
void test_a_stop_publishes_each_region_that_was_cut() {
    with_counted_regions([](crucible::test::TraceRig& rig, BackgroundThread const& bt, Published& published,
                            auto running) noexcept {
        record_iterations(rig, kIterations);
        static_cast<void>(std::move(running).stop());
        CRUCIBLE_TEST_ASSERT(kTest, published.regions.load_acquire() == bt.iterations_completed.get());
        CRUCIBLE_TEST_ASSERT(kTest,
                             bt.total_processed.load_acquire() + rig.ring_size().peek() == rig.ring_total_produced());
    });
}

}  // namespace

int main() {
    test_a_kept_marker_counts_each_batch_one_time();
    test_the_count_is_right_after_each_marker();
    test_a_long_packing_leaves_no_marker_in_the_channel();
    test_a_region_keeps_its_place();
    test_a_reset_between_two_steps_keeps_the_markers();
    test_an_end_between_two_steps_waits_for_the_publish();
    test_a_flush_waits_for_each_region();
    test_a_reset_of_the_pipeline_counts_each_op();
    test_a_mark_of_a_job_drops_the_region_in_hand(Loop::changing);
    test_a_mark_of_a_job_drops_the_region_in_hand(Loop::equal);
    test_a_stop_publishes_each_region_that_was_cut();
    ::fixy::report(::fixy::Sink::Out, "test_commit_markers: all tests passed\n");
    return 0;
}
