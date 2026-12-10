// The pipeline pairs each tail of the tail ring of the metadata log with its
// op (crucible/ScalarTail.h), and puts the tail into the op of the region.
//
// The record path publishes the tail of an op before its entry, in the slot
// that it reserved for the op (try_record_tailed of crucible/ValidatedOp.h).
// The detect stage pairs the next tail with the op at the position that the
// tail holds.  A tail of a position before the op names an op that the stage
// read with no tail, so the stage ends the process: each later pairing would
// slip by one op.
//
// The checks:
//   - an iteration of four ops whose third op has a tail of two scalars
//     builds regions whose third op holds the two scalars, and no other op
//     holds a tail.  The publish stage releases each tail.
//   - two tails out of order end the detect stage, in a child process.

#include <crucible/BackgroundThread.h>
#include <crucible/IterationDetector.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/ScalarTail.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "test_harness.h"
#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using crucible::BackgroundThread;
using crucible::ScalarTail;
using crucible::ScalarTailSlot;
using crucible::ScalarType2;
using crucible::TraceRing;

constexpr uint32_t kOpsPerIteration = 4;
constexpr uint32_t kTailedOp = 2;
constexpr uint32_t kIterations = 24;
constexpr uint64_t kSchemaBase = 0xA000;
constexpr uint64_t kShapeBase = 0xB000;

// The entry of the op at a place of an iteration.  The op of the tail holds
// five scalar slots, the last one the digest of its overflow, as an entry
// that overflows holds them.
[[nodiscard]] TraceRing::Entry entry_at(uint32_t place) noexcept {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{kSchemaBase + place};
    entry.shape_hash = crucible::ShapeHash{kShapeBase + place};
    if (place == kTailedOp) {
        entry.num_scalar_args = uint8_t{crucible::kScalarSlots};
        entry.scalar_values.set(::fixy::index<4>(), int64_t{0x7A11});
    }
    return entry;
}

// The tail of the op of an iteration: two data scalars at the positions 5 and
// 6, whose values the iteration gives.
[[nodiscard]] ScalarTail tail_of(uint32_t iteration) noexcept {
    ScalarTail tail{};
    const int64_t base = int64_t{iteration} * 10;
    CRUCIBLE_TEST_ASSERT(kTest, tail.try_append(base, 5, ScalarType2::FLOAT));
    CRUCIBLE_TEST_ASSERT(kTest, tail.try_append(base + 1, 6, ScalarType2::FLOAT));
    return tail;
}

// Records the op at a place of an iteration, with its tail when it has one.
void record_op(crucible::test::TraceRig& rig, uint32_t iteration, uint32_t place) noexcept {
    const TraceRing::Entry entry = entry_at(place);
    const ::fixy::FixedArray<crucible::TensorMeta, 1> no_records{};
    const bool is_recorded = crucible::test::with_synthetic_op(
        entry, no_records, 0, [&rig, iteration, place](crucible::ValidatedOp const& op) noexcept {
            if (place == kTailedOp) return rig.record_tailed(op, tail_of(iteration));
            return rig.record(op);
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_recorded && "the ring and the tail ring hold the run");
}

// The callback of each region.  It runs on the thread of the publish stage,
// and the test reads its counts after the stop, which joins that thread.
struct TailCheck {
    ::fixy::Atomic<uint64_t> regions{0u};
    ::fixy::Atomic<uint64_t> wrong_regions{0u};

    void on_region_ready(::foundation::effects::Bg const&, BackgroundThread::PublishStage const&,
                         BackgroundThread::PublishedRegion const& ready) noexcept;
};

// A region holds whole iterations of the four ops, and only the third op of
// each holds a tail: the two scalars at the positions 5 and 6, with the tag
// FLOAT and the values of one iteration.
void TailCheck::on_region_ready(::foundation::effects::Bg const&, BackgroundThread::PublishStage const&,
                                BackgroundThread::PublishedRegion const& ready) noexcept {
    const crucible::DagRef<crucible::RegionNode const> region = ready.region;
    // The detector takes a period of at least its minimum, so a region can
    // hold some iterations of the loop.
    bool is_right = region->num_ops() != 0 && region->num_ops() % kOpsPerIteration == 0;
    for (uint32_t index = 0; is_right && index < region->num_ops(); ++index) {
        const crucible::TraceEntry& op = region->op_at(index);
        const ::fixy::View<const ScalarTailSlot> tail = op.scalar_tail();
        const uint32_t place =
            ::fixy::narrow<uint32_t>(op.schema_hash.raw() - kSchemaBase).expect("the schema of an op names its place");
        if (place != kTailedOp) {
            is_right = tail.size() == 0;
            continue;
        }
        const ScalarTailSlot first = *tail.get(0).expect("the op of the tail holds two scalars");
        const ScalarTailSlot second = *tail.get(1).expect("the op of the tail holds two scalars");
        is_right = tail.size() == 2 && first.position == 5 && second.position == 6 && first.tag == ScalarType2::FLOAT
                && second.tag == ScalarType2::FLOAT && first.value % 10 == 0 && second.value == first.value + 1;
    }
    (void)regions.fetch_add_acq_rel(1u);
    if (!is_right) (void)wrong_regions.fetch_add_acq_rel(1u);
}

void test_tails_pair_with_their_ops() {
    TailCheck check{};
    const BackgroundThread::RegionReadyCall on_ready =
        BackgroundThread::RegionReadyCall::bind<&TailCheck::on_region_ready>(check);
    crucible::test::TraceRig rig{};
    crucible::with_background_thread(::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(),
                                     {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready)))},
                                     [&rig](BackgroundThread const& bt, auto stopped) noexcept {
                                         auto running = std::move(stopped).start(
                                             ::fixy::InitLoadCtx{::foundation::effects::testing::init()});
                                         for (uint32_t iteration = 0; iteration < kIterations; ++iteration) {
                                             for (uint32_t place = 0; place < kOpsPerIteration; ++place)
                                                 record_op(rig, iteration, place);
                                         }
                                         CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                                         static_cast<void>(std::move(running).stop());
                                     });
    CRUCIBLE_TEST_ASSERT(kTest, check.regions.load_acquire() > 0 && "the pipeline published no region");
    CRUCIBLE_TEST_ASSERT(kTest, check.wrong_regions.load_acquire() == 0
                                    && "a region held a tail on the wrong op, or other scalars");
    // The floor of the last commit marker keeps only the tails of the ops
    // that the detect stage holds: the last K ops and the iteration of at
    // most two periods of the loop before them.
    constexpr uint64_t kHeldTailsMax = (crucible::IterationDetector::K + 2 * kOpsPerIteration) / kOpsPerIteration + 1;
    const uint64_t produced = ::fixy::bit_cast<uint64_t>(rig.tails_produced());
    const uint64_t released = ::fixy::bit_cast<uint64_t>(rig.tails_released());
    CRUCIBLE_TEST_ASSERT(kTest, produced == kIterations);
    CRUCIBLE_TEST_ASSERT(kTest, released > 0 && produced - released <= kHeldTailsMax
                                    && "the floor of the last commit marker kept a tail of an op that no stage holds");
    ::fixy::check::pass(kTest, "  test_tails_pair_with_their_ops:     PASSED (regions={})\n",
                        check.regions.load_acquire());
}

// A tail of the op at position 1, and then a tail of the op at position 0.
// The op at position 0 finds the first tail of a later op and takes no tail.
// The op at position 1 takes it.  The op at position 2 then finds a tail of
// position 0, an op that the stage read with no tail, and the stage ends the
// process.
void test_a_tail_out_of_order_ends_the_detect_stage(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            crucible::test::TraceRig rig{};
            ScalarTail late = tail_of(1);
            late.set_trace_position(crucible::TracePosition{1});
            ScalarTail early = tail_of(0);
            early.set_trace_position(crucible::TracePosition{0});
            CRUCIBLE_TEST_ASSERT(kTest, rig.append_tail(late) && rig.append_tail(early));
            for (uint32_t place = 0; place < 3; ++place)
                CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry_at(0)));
            crucible::with_background_thread(::foundation::effects::testing::test().alloc, rig.ring_side(),
                                             rig.log_side(), {}, [](BackgroundThread const& bt, auto stopped) noexcept {
                                                 auto running = std::move(stopped).start(
                                                     ::fixy::InitLoadCtx{::foundation::effects::testing::init()});
                                                 static_cast<void>(bt.flush(kTest));
                                                 static_cast<void>(std::move(running).stop());
                                             });
        },
        ::fixy::TextView{"foundation: fatal invariant failed: paired >= position"});
    ::fixy::check::pass(test, "  test_a_tail_out_of_order_ends:     PASSED\n");
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    // First, while the test process has one thread: the death test runs in a
    // child process.
    test_a_tail_out_of_order_ends_the_detect_stage(test);
    test_tails_pair_with_their_ops();
    ::fixy::check::pass(test, "test_background_thread_scalar_tails: 2 groups, all passed\n");
    return 0;
}
