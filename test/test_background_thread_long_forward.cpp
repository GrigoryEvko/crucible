// Forwards of a wrapped module with more ops than the history of the detector
// holds, and with more ops than an iteration holds, through the whole
// background pipeline.  The detect stage holds no op that no future iteration
// can hold, so its ring stays at its bound, and such a forward gives no
// iteration.  The shorter forwards before and after it give theirs.
//
// The producer of the test waits for the pipeline with sleeps, and it does not
// spin, so the count of its instructions does not depend on the load of the
// host.

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>

#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

using crucible::BackgroundThread;
using crucible::IterationDetector;
using crucible::MetaIndex;
using crucible::TraceRing;
using crucible::test::TraceRig;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The pause of a wait for the pipeline, in nanoseconds.
constexpr std::uint64_t kPollNanos = 100000;

constexpr std::uint32_t kShortOps = 8;
constexpr std::uint32_t kLongestOps = IterationDetector::MAX_PERIOD;
constexpr std::uint32_t kPastTheHistory = IterationDetector::HISTORY_MAX_CAPACITY + 5000;
// More ops than the detect stage holds, and fewer than the history.
constexpr std::uint32_t kPastTheHeld = IterationDetector::MAX_HELD_OPS + 5000;
static_assert(kPastTheHeld < IterationDetector::HISTORY_MAX_CAPACITY);

void pause_once() noexcept {
    const auto pause = ::fixy::time::mint_bounded_sleep<kPollNanos>(kTest);
    static_cast<void>(pause.sleep_for(kPollNanos));
}

// Puts one op into the ring, and waits while the ring is full.
void append_op(TraceRig& rig, std::uint64_t schema) noexcept {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{schema};
    entry.shape_hash = crucible::ShapeHash{0x470};
    while (!rig.has_room())
        pause_once();
    CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, MetaIndex::none()));
}

// The producer of forwards of one wrapped module.  Two forwards of one count
// of ops are the same ops.
class ForwardProducer {
public:
    explicit ForwardProducer(::fixy::Ref<TraceRig> rig, ::fixy::Ref<BackgroundThread const> bt) : rig_{rig}, bt_{bt} {}

    // The entry of a forward and its ops.
    void begin_forward(std::uint32_t ops) noexcept {
        bt_->note_mark(IterationDetector::MarkKind::forward_entry, rig_->ring_total_produced());
        run_ops(ops);
    }

    // The foreground left the region that it replayed, at an op that the ring
    // does not hold.  The detector starts again from an empty history.
    void leave_region() noexcept {
        bt_->request_restart(rig_->ring_total_produced(), crucible::SchemaHash{0x20}, crucible::ShapeHash{0x20});
    }

    // The entry of an iteration of a training loop.
    void mark_iteration() noexcept {
        bt_->note_mark(IterationDetector::MarkKind::iteration_entry, rig_->ring_total_produced());
    }

    // Ops that no earlier op equals, and no mark.
    void run_ops(std::uint32_t ops) noexcept {
        for (std::uint32_t position = 0; position < ops; ++position)
            append_op(*rig_, 0x100000 + position);
    }

    // A whole forward with its exit.  The detect stage takes the exit at the
    // next op, so one op of the program follows, which is part of no forward.
    void run_forward(std::uint32_t ops) noexcept {
        begin_forward(ops);
        bt_->note_exit({.length = ops, .model = IterationDetector::ModelNumber{0}, .is_whole = true, .use = {}},
                       rig_->ring_total_produced());
        append_op(*rig_, 0x10);
    }

    void wait_for_pipeline() const noexcept {
        while (bt_->total_processed.load_acquire() < rig_->ring_total_produced())
            pause_once();
    }

    // The forwards that became an iteration at their exit, after the pipeline is through with each op.
    [[nodiscard]] std::uint64_t forward_iterations() const noexcept {
        wait_for_pipeline();
        return bt_->boundary_sources.of(IterationDetector::BoundarySource::forward_mark);
    }

private:
    ::fixy::Ref<TraceRig> rig_;
    ::fixy::Ref<BackgroundThread const> bt_;
};

// Runs body with the producer of a started pipeline, stops the pipeline, and
// gives what read gives for the thread and its stopped handle.
template <class Body, class Read>
[[nodiscard]] std::uint64_t run_pipeline(Body const& body, Read const& read) {
    TraceRig rig{};
    std::uint64_t result = 0;
    crucible::with_background_thread(
        kAlloc, rig.ring_side(), rig.log_side(), {},
        [&rig, &body, &read, &result](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});
            ForwardProducer producer{::fixy::erase_brand(::fixy::to(rig)), ::fixy::erase_brand(::fixy::to(bt))};
            body(producer);
            producer.wait_for_pipeline();
            auto const quiescent = std::move(running).stop();
            result = read(bt, quiescent);
        });
    return result;
}

// The forwards that became an iteration at their exit.
constexpr auto kForwardIterations = [](BackgroundThread const& bt, auto const& /*quiescent*/) noexcept {
    return std::uint64_t{bt.boundary_sources.of(IterationDetector::BoundarySource::forward_mark)};
};

// A forward with more ops than the history follows two short ones.  The
// process goes on, the long forward is no iteration, and the short forwards
// after it are iterations again.
void test_a_forward_past_the_history_is_no_iteration() {
    std::uint64_t before = 0;
    const std::uint64_t all = run_pipeline(
        [&before](ForwardProducer& producer) noexcept {
            producer.run_forward(kShortOps);
            producer.run_forward(kShortOps);
            producer.run_forward(kPastTheHistory);
            before = producer.forward_iterations();
            producer.run_forward(kShortOps);
            producer.run_forward(kShortOps);
        },
        kForwardIterations);
    CRUCIBLE_TEST_ASSERT(kTest, before == 1);
    CRUCIBLE_TEST_ASSERT(kTest, all >= before + 1 && all <= before + 2);
    ::fixy::check::pass(kTest, "  test_a_forward_past_the_history_is_no_iteration: PASSED\n");
}

// The ops that the detect stage holds after body.
template <class Body>
[[nodiscard]] std::uint64_t held_ops_after(Body const& body) {
    return run_pipeline(body, [](BackgroundThread const& /*bt*/, auto const& quiescent) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, quiescent.detector_history_count() <= IterationDetector::HISTORY_MAX_CAPACITY);
        return quiescent.pending_op_count();
    });
}

// Of a long stretch, the detect stage holds the newest MAX_HELD_OPS ops, for each
// way that such a stretch starts: a forward after another one, a forward whose
// replay left its region at once, so its entry is the first op of an empty
// history, the first forward of a session, and the first iteration of a training
// loop.  The iteration also goes on past the history, where the detector forgets
// the mark at its start.
void test_the_held_ops_of_a_long_stretch_are_bounded() {
    constexpr std::uint64_t kHeld = IterationDetector::MAX_HELD_OPS;
    CRUCIBLE_TEST_ASSERT(kTest, held_ops_after([](ForwardProducer& producer) noexcept {
                                    producer.run_forward(kShortOps);
                                    producer.begin_forward(kPastTheHeld);
                                }) == kHeld);
    CRUCIBLE_TEST_ASSERT(kTest, held_ops_after([](ForwardProducer& producer) noexcept {
                                    producer.run_forward(kShortOps);
                                    producer.run_forward(kShortOps);
                                    producer.leave_region();
                                    producer.begin_forward(kPastTheHeld);
                                }) == kHeld);
    CRUCIBLE_TEST_ASSERT(kTest, held_ops_after([](ForwardProducer& producer) noexcept {
                                    producer.begin_forward(kPastTheHeld);
                                }) == kHeld);
    CRUCIBLE_TEST_ASSERT(kTest, held_ops_after([](ForwardProducer& producer) noexcept {
                                    producer.mark_iteration();
                                    producer.run_ops(kPastTheHistory);
                                }) == kHeld);
    ::fixy::check::pass(kTest, "  test_the_held_ops_of_a_long_stretch_are_bounded: PASSED\n");
}

// The largest iteration is a forward of MAX_PERIOD ops.  The history holds two
// forwards of one op more, and each of them is no iteration, because the build
// and the plan size their scratch for MAX_PERIOD ops.
void test_the_longest_iteration_is_one_forward() {
    const auto run_two = [](std::uint32_t ops) {
        return run_pipeline(
            [ops](ForwardProducer& producer) noexcept {
                producer.run_forward(ops);
                producer.run_forward(ops);
            },
            kForwardIterations);
    };
    CRUCIBLE_TEST_ASSERT(kTest, run_two(kLongestOps) == 1);
    CRUCIBLE_TEST_ASSERT(kTest, run_two(kLongestOps + 1) == 0);
    ::fixy::check::pass(kTest, "  test_the_longest_iteration_is_one_forward: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_background_thread_long_forward:\n");
    test_a_forward_past_the_history_is_no_iteration();
    test_the_held_ops_of_a_long_stretch_are_bounded();
    test_the_longest_iteration_is_one_forward();
    ::fixy::check::pass(kTest, "test_background_thread_long_forward: all tests passed\n");
    return 0;
}
