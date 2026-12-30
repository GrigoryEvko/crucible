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
// The stage holds a copy of the tail of each op that it holds, so the tail
// leaves the ring with the batch of its op, also while no iteration ended.
//
// The checks:
//   - each op of a region holds the tail that its record gave, and no other op
//     holds one.  Each tail names the place of its op and the count of the ops
//     before it, so a tail that is lost, that comes two times or that goes to a
//     different op gives a wrong region.
//   - each op of a region holds the stored flags of its entry, with no gradient mode
//     and no tag of slot 4 in their byte.
//   - the same with ops between two forwards that have tails, and after a restart
//     of the detector.
//   - one forward records more tailed ops than the tail ring holds.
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
using crucible::IterationDetector;
using crucible::ScalarTail;
using crucible::ScalarTailSlot;
using crucible::ScalarType2;
using crucible::TraceRing;

// The schema hash of an op holds its place in the iteration, and bit 0 holds whether
// the op has a tail.
constexpr uint64_t kSchemaBase = 0x100000;
[[nodiscard]] constexpr crucible::SchemaHash schema_of(uint64_t place, bool has_tail) noexcept {
    return crucible::SchemaHash{kSchemaBase + 2 * place + (has_tail ? 1 : 0)};
}

// The count of the scalars of the tail of a place, 2 to 6.
[[nodiscard]] constexpr uint64_t scalars_of(uint64_t place) noexcept { return 2 + place % 5; }

// The tail of the op at a place, with serial ops recorded before it: data scalars from
// the position 5 on, the place first and then the serial number in each one.
[[nodiscard]] ScalarTail tail_of(uint64_t place, uint64_t serial) noexcept {
    ScalarTail tail{};
    for (uint32_t at = 0; at < scalars_of(place); ++at) {
        const uint64_t value = at == 0 ? place : serial;
        CRUCIBLE_TEST_ASSERT(kTest, tail.try_append(::fixy::bit_cast<int64_t>(value),
                                                    ::fixy::wrapping_narrow<uint8_t>(5 + at), ScalarType2::FLOAT));
    }
    return tail;
}

// The flags of the entry of each op: the backward phase and the mutability, which an op
// of a region stores in one byte, and the gradient mode, which it holds in a field.
constexpr crucible::OpFlags kRecordedFlags =
    crucible::OpFlags{}.with_phase(crucible::TrainingPhase::BACKWARD).with_mutable().with_grad_enabled();

// True when the op holds the gradient mode in its field, and in the byte of its flags
// the phase and the mutability alone.
[[nodiscard]] bool holds_its_flags(crucible::TraceEntry const& op) noexcept {
    return op.grad_enabled && op.flags.bits() == 0x06 && op.flags.is_mutable()
        && op.flags.phase() == crucible::TrainingPhase::BACKWARD;
}

// Records the op at a place, with its tail when it has one.  The op of a tail holds
// five scalar slots, the last one the digest of its overflow, as an entry that
// overflows holds them, and the tag of that slot stands in the flags of the entry.
// Returns false when a ring refused the op.
[[nodiscard]] bool record_op(crucible::test::TraceRig& rig, uint64_t place, bool has_tail) noexcept {
    TraceRing::Entry entry{};
    entry.schema_hash = schema_of(place, has_tail);
    entry.shape_hash = crucible::ShapeHash{0xB000 + place};
    entry.op_flags = kRecordedFlags;
    if (has_tail) {
        entry.num_scalar_args = uint8_t{crucible::kScalarSlots};
        entry.scalar_values.set(::fixy::index<4>(), int64_t{0x7A11});
        entry.op_flags = kRecordedFlags.with_fifth_tag(ScalarType2::FLOAT);
    }
    const ::fixy::FixedArray<crucible::TensorMeta, 1> no_records{};
    return crucible::test::with_synthetic_op(
        entry, no_records, 0, [&rig, place, has_tail](crucible::ValidatedOp const& op) noexcept {
            if (has_tail) return rig.record_tailed(op, tail_of(place, rig.ring_total_produced()));
            return rig.record(op);
        });
}

// True when each op of the region holds its flags and its own tail: an op whose schema
// names a tail holds the scalars of its place, whose serial numbers grow with the ops,
// and each other op holds none.
[[nodiscard]] bool holds_its_tails(crucible::RegionNode const& region) noexcept {
    ::fixy::Option<uint64_t> first_serial{::fixy::none};
    for (uint32_t index = 0; index < region.num_ops(); ++index) {
        const crucible::TraceEntry& op = region.op_at(index);
        if (!holds_its_flags(op)) return false;
        const uint64_t word = op.schema_hash.raw() - kSchemaBase;
        const uint64_t place = word / 2;
        const ::fixy::View<const ScalarTailSlot> tail = op.scalar_tail();
        if (word % 2 == 0) {
            if (tail.size() != 0) return false;
            continue;
        }
        if (tail.size() != scalars_of(place)) return false;
        uint32_t at = 0;
        for (const ScalarTailSlot& slot : tail) {
            const uint64_t value = ::fixy::bit_cast<uint64_t>(slot.value);
            if (slot.position != 5 + at || slot.tag != ScalarType2::FLOAT) return false;
            if (at == 0 && value != place) return false;
            if (at != 0) {
                const uint64_t serial_of_first = value - index;
                if (first_serial.is_none()) first_serial = ::fixy::some(serial_of_first);
                if (!first_serial.is_some_and(
                        [serial_of_first](uint64_t first) noexcept { return first == serial_of_first; }))
                    return false;
            }
            ++at;
        }
    }
    return region.num_ops() != 0;
}

// The callback of each region.  It runs on the thread of the publish stage,
// and the test reads its counts after the stop, which joins that thread.
struct TailCheck {
    ::fixy::Atomic<uint64_t> regions{0u};
    ::fixy::Atomic<uint64_t> wrong_regions{0u};
    ::fixy::Atomic<uint64_t> ops_of_last{0u};

    void on_region_ready(crucible::MakeRegionCtx const&, BackgroundThread::PublishStage const&,
                         BackgroundThread::PublishedRegion const& ready) noexcept {
        (void)regions.fetch_add_acq_rel(1u);
        ops_of_last.store_release(ready.region->num_ops());
        if (!holds_its_tails(*ready.region)) (void)wrong_regions.fetch_add_acq_rel(1u);
    }
};

// Runs body with a rig and a pipeline, and checks after a flush and the stop that each
// region holds its tails, that at least least_regions came, and that the log holds no
// tail that the pipeline read.  Gives the count of the ops of the last region.
template <class Body>
[[nodiscard]] uint64_t check_stream(uint64_t least_regions, Body const& body) {
    TailCheck check{};
    const BackgroundThread::RegionReadyCall on_ready =
        BackgroundThread::RegionReadyCall::bind<&TailCheck::on_region_ready>(check);
    crucible::test::TraceRig rig{};
    crucible::with_background_thread(::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(),
                                     {.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(on_ready)))},
                                     [&rig, &body](BackgroundThread const& bt, auto stopped) noexcept {
                                         auto running = std::move(stopped).start(
                                             ::fixy::InitLoadCtx{::foundation::effects::testing::init()});
                                         body(rig, bt);
                                         CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                                         CRUCIBLE_TEST_ASSERT(kTest, rig.tails_released() == rig.tails_produced());
                                         static_cast<void>(std::move(running).stop());
                                     });
    CRUCIBLE_TEST_ASSERT(kTest, check.regions.load_acquire() >= least_regions && "the pipeline published no region");
    CRUCIBLE_TEST_ASSERT(kTest, check.wrong_regions.load_acquire() == 0
                                    && "a region held a tail on the wrong op, or other scalars");
    return check.ops_of_last.load_acquire();
}

// Periods of some lengths, with a tail at each op, at some ops, at the last op alone
// and at no op.  The search of periods cuts them with K ops past each cut.
void test_tails_pair_with_their_ops() {
    for (const uint64_t period : ::fixy::FixedArray<uint64_t, 4>{4, 7, 257, 700}) {
        for (const uint64_t step : ::fixy::FixedArray<uint64_t, 4>{1, 3, period, period + 1}) {
            const uint64_t ops =
                check_stream(1, [period, step](crucible::test::TraceRig& rig, BackgroundThread const&) noexcept {
                    for (uint64_t op = 0; op < 24 * period; ++op) {
                        const uint64_t place = op % period;
                        CRUCIBLE_TEST_ASSERT(kTest, record_op(rig, place, place % step == step - 1));
                    }
                });
            CRUCIBLE_TEST_ASSERT(kTest, ops % period == 0 && "a region holds a part of an iteration");
        }
    }
    ::fixy::check::pass(kTest, "  test_tails_pair_with_their_ops:     PASSED\n");
}

constexpr IterationDetector::ModelNumber kModel{0};

// Records one forward of ops ops with its entry and its exit.  Each op whose place is a
// multiple of step has a tail.  A flush after each kOpsOfAFlush ops keeps the two rings
// far from full.
void record_forward(crucible::test::TraceRig& rig, BackgroundThread const& bt, uint64_t ops, uint64_t step) noexcept {
    constexpr uint64_t kOpsOfAFlush = 4096;
    bt.note_mark(IterationDetector::MarkKind::forward_entry, rig.ring_total_produced());
    for (uint64_t place = 0; place < ops; ++place) {
        CRUCIBLE_TEST_ASSERT(kTest, record_op(rig, place, place % step == 0) && "a ring refused an op of the forward");
        if (place % kOpsOfAFlush == kOpsOfAFlush - 1) CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
    }
    bt.note_exit({.length = ::fixy::narrow<uint32_t>(ops).expect("a short forward"),
                  .model = kModel,
                  .is_whole = true,
                  .use = {}},
                 rig.ring_total_produced());
}

// The ops between two forwards are part of no region, and their tails go with them.
void test_a_skipped_tail_goes_to_no_op() {
    constexpr uint64_t kOps = 300;
    const uint64_t ops = check_stream(8, [](crucible::test::TraceRig& rig, BackgroundThread const& bt) noexcept {
        for (uint64_t forward = 0; forward < 10; ++forward) {
            record_forward(rig, bt, kOps, 2);
            for (uint64_t op = 0; op < 5 + forward; ++op)
                CRUCIBLE_TEST_ASSERT(kTest, record_op(rig, 5000 + op, op % 3 != 1));
        }
    });
    CRUCIBLE_TEST_ASSERT(kTest, ops == kOps && "a region is not one forward");
    ::fixy::check::pass(kTest, "  test_a_skipped_tail_goes_to_no_op:  PASSED\n");
}

// A restart drops the held ops with their tails, so the ops after it take their own.
// Each round ends inside an iteration, and its flush publishes its regions before the
// request makes them stale.
void test_a_restart_drops_the_held_tails() {
    const uint64_t ops = check_stream(3, [](crucible::test::TraceRig& rig, BackgroundThread const& bt) noexcept {
        for (uint64_t round = 0; round < 3; ++round) {
            if (round != 0) {
                CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                bt.request_restart(rig.ring_total_produced(), schema_of(100 * round, false),
                                   crucible::ShapeHash{0xB000 + 100 * round});
            }
            for (uint64_t op = 0; op < 12 * 40 + 17; ++op)
                CRUCIBLE_TEST_ASSERT(kTest, record_op(rig, 100 * round + op % 40, op % 40 % 3 == 1));
        }
    });
    CRUCIBLE_TEST_ASSERT(kTest, ops % 40 == 0 && "a region holds a part of an iteration");
    ::fixy::check::pass(kTest, "  test_a_restart_drops_the_held_tails: PASSED\n");
}

// Each op of a forward has a tail, and the forward has more ops than the tail ring has
// records.  The tails leave the ring while the forward is open, so no op is lost, and
// two equal forwards give a region of each op.
void test_a_forward_can_have_more_tails_than_the_ring() {
    constexpr uint64_t kOps = crucible::MetaLog::TAIL_CAPACITY + 4096;
    const uint64_t ops = check_stream(1, [](crucible::test::TraceRig& rig, BackgroundThread const& bt) noexcept {
        for (uint64_t forward = 0; forward < 2; ++forward)
            record_forward(rig, bt, kOps, 1);
    });
    CRUCIBLE_TEST_ASSERT(kTest, ops == kOps && "the region misses an op of the forward");
    ::fixy::check::pass(kTest, "  test_a_forward_can_have_more_tails: PASSED\n");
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
            ScalarTail late = tail_of(1, 1);
            late.set_trace_position(crucible::TracePosition{1});
            ScalarTail early = tail_of(0, 0);
            early.set_trace_position(crucible::TracePosition{0});
            CRUCIBLE_TEST_ASSERT(kTest, rig.append_tail(late) && rig.append_tail(early));
            TraceRing::Entry entry{};
            entry.schema_hash = schema_of(0, false);
            for (uint32_t op = 0; op < 3; ++op)
                CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry));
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
    test_a_skipped_tail_goes_to_no_op();
    test_a_restart_drops_the_held_tails();
    test_a_forward_can_have_more_tails_than_the_ring();
    ::fixy::check::pass(test, "test_background_thread_scalar_tails: 5 groups, all passed\n");
    return 0;
}
