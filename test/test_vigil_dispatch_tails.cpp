// The tail of an op (crucible/ScalarTail.h), driven through record_op and
// dispatch_op.  One op of the loop has seven scalars, as a fused optimizer
// step has, so its entry overflows: the first four stay inline, and the
// digest slot folds the rest.  The two data scalars at the positions 4 and 6
// go into the tail of the op, and the digest folds their tags and no value.
// So a new value of each keeps the guard word, the loop replays with no
// divergence, and the replay binds the value of each from the tail.
//
// The replay refuses an op of a tail whose live op gives no tail, and a live
// op with a tail whose region op binds none of it.  Each refusal ends the
// process, in a child.

#include "vigil_dispatch.h"

#include <crucible/ScalarTail.h>
#include <crucible/Vigil.h>
#include "../vessel/torch/entry_slots.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include "vigil_harness.h"

#include <cstdint>

using namespace crucible;

namespace test_vigil_dispatch {
namespace {

using crucible::vessel::TensorOverflow;
using crucible::vessel::ScalarArgs;

// The op with seven scalars.  Its index is before K, so the alignment passes
// it, and each later iteration replays it.
constexpr uint32_t kFusedOp = 2;
static_assert(kFusedOp < K);

// The scalars of the fused op: four structural integers, the data value
// eps at the position 4, a structural integer at the position 5, and the
// data value lr at the position 6.  eps and lr change at each iteration.
struct FusedScalars {
    double eps = 0.0;
    double lr = 0.0;
};

[[nodiscard]] FusedScalars fused_of(uint32_t iteration) {
    return FusedScalars{.eps = 1e-8 * static_cast<double>(iteration + 1),
                        .lr = 1e-3 * static_cast<double>(iteration + 1)};
}

// The fused op also has two tensor lists, of the lengths 2 and 3, as a fused
// optimizer step has its lists of parameters and of gradients.
[[nodiscard]] ScalarArgs<true> fused_args(FusedScalars scalars) {
    ScalarArgs<true> args{};
    for (int64_t structural = 1; structural <= 4; ++structural)
        args.push(structural, ScalarType2::INT, ScalarRole::STRUCTURAL);
    args.push(::fixy::bit_cast<int64_t>(scalars.eps), ScalarType2::FLOAT, ScalarRole::DATA);
    args.push(int64_t{9}, ScalarType2::INT, ScalarRole::STRUCTURAL);
    args.push(::fixy::bit_cast<int64_t>(scalars.lr), ScalarType2::FLOAT, ScalarRole::DATA);
    args.lists.fold(2);
    args.lists.fold(3);
    return args;
}

// The op of the loop at the index, with the scalars of the iteration for the
// fused op, and the guard word that the record path gives it.
[[nodiscard]] OpData make_tailed_op(uint32_t iteration, uint32_t op, FusedScalars scalars) {
    OpData d = make_op(iteration, op);
    crucible::vessel::ListShape lists{};
    if (op == kFusedOp) {
        const ScalarArgs<true> args = fused_args(scalars);
        crucible::vessel::write_scalar_slots(d.entry, args, TensorOverflow{});
        lists = args.lists;
    }
    d.entry.shape_hash = crucible::vessel::compute_shape_hash(crucible::test::records_of(d.metas, d.entry.num_inputs),
                                                              d.entry, OpDepth{}, crucible::EntryMarks::none, lists);
    return d;
}

// How an op of the loop gives its tail to the Vigil.
enum class TailGift : uint8_t {
    // The fused op gives its tail, as each recording path does.
    given,
    // No op gives a tail, as a recording path that forgets the tail does.
    withheld,
};

// Gives the tail of the fused op to the record stack, as a recording path
// does just before the dispatch.
void give_tail(Vigil& vigil, FusedScalars scalars) {
    const VigilFgCtx fg = vigil.mint_producer_context();
    crucible::vessel::give_scalar_tail(vigil.op_record_stack(fg), fused_args(scalars), TensorOverflow{});
}

void record_tailed_ops(Vigil& vigil, uint32_t iteration, uint32_t count, TailGift gift) {
    for (uint32_t op = 0; op < count; ++op) {
        const OpData d = make_tailed_op(iteration, op, fused_of(iteration));
        if (op == kFusedOp && gift == TailGift::given) give_tail(vigil, fused_of(iteration));
        (void)crucible::test::record_synthetic(vigil, d.entry, d.metas, d.n_metas);
    }
}

[[nodiscard]] DispatchResult dispatch_tailed_op(Vigil& vigil, uint32_t iteration, uint32_t op, TailGift gift) {
    const OpData d = make_tailed_op(iteration, op, fused_of(iteration));
    if (op == kFusedOp && gift == TailGift::given) give_tail(vigil, fused_of(iteration));
    return crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
}

// The value that the replay bound last to the scalar of the fused op at the
// position.
[[nodiscard]] int64_t bound_at(Vigil& vigil, uint8_t position) {
    const VigilFgCtx fg = vigil.mint_producer_context();
    return vigil
        .with_bound_scalars(fg,
                            [position](::fixy::View<const Vigil::BoundScalar> slots) noexcept {
                                for (const Vigil::BoundScalar& bound : slots) {
                                    if (bound.op == OpIndex{kFusedOp} && bound.position == position)
                                        return ::fixy::some(bound.value);
                                }
                                return ::fixy::Option<int64_t>{::fixy::none};
                            })
        .expect("the region binds the scalar of the fused op at the position");
}

// A Vigil whose region holds the loop, recorded with the gift, and whose
// context replays it from op 0 of the iteration 4.
void record_and_activate(Vigil& vigil, TailGift gift) {
    record_tailed_ops(vigil, 0, NUM_OPS, gift);
    record_tailed_ops(vigil, 1, NUM_OPS, gift);
    record_tailed_ops(vigil, 2, IterationDetector::K, gift);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    for (uint32_t op = 0; op < NUM_OPS; ++op) {
        const DispatchResult result = dispatch_tailed_op(vigil, 3, op, gift);
        CRUCIBLE_FATAL_INVARIANT(result.is_compiled() == (op >= K));
    }
}

}  // namespace

// The fused op records with its tail, and the region holds the two data
// scalars of the tail.  A new eps and a new lr at each iteration replay as a
// match, and the replay binds each from the tail.  Before the tail, the
// digest folded the value of eps and of lr, so each new value gave the op a
// new guard word: the loop had no period, and the wait for a region failed.
void test_dispatch_binds_each_scalar_of_a_tail() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    record_and_activate(vigil, TailGift::given);
    {
        const VigilFgCtx fg = vigil.mint_producer_context();
        const std::size_t slots = vigil.with_bound_scalars(
            fg, [](::fixy::View<const Vigil::BoundScalar> run) noexcept { return run.size(); });
        CRUCIBLE_FATAL_INVARIANT(slots == 2 && "the region binds the two data scalars of the tail");
        // The tail of the fused op of the region holds the scalars from the
        // position 4 on (eps, the structural 9 and lr), then the lengths of
        // its two lists.  The structural scalar and the lengths bind nothing.
        const bool holds_lengths =
            vigil.context()
                .with_active_region([](RegionNode const& region) noexcept {
                    const ::fixy::View<const ScalarTailSlot> tail = region.op_at(kFusedOp).scalar_tail();
                    if (tail.size() != 5) return false;
                    const ScalarTailSlot structural = *tail.get(1).expect("the tail holds 5");
                    if (structural.role != TailRole::STRUCTURAL || structural.value != 9) return false;
                    const ScalarTailSlot first = *tail.get(3).expect("the tail holds 5");
                    const ScalarTailSlot second = *tail.get(4).expect("the tail holds 5");
                    return first.role == TailRole::LENGTH && first.position == 0 && first.value == 2
                        && second.role == TailRole::LENGTH && second.position == 1 && second.value == 3;
                })
                .expect("the Vigil replays a region");
        CRUCIBLE_FATAL_INVARIANT(holds_lengths && "the region holds the lengths of the lists of the fused op");
    }
    const uint64_t compiled_before = vigil.compiled_iterations();
    for (uint32_t iteration = 4; iteration < 8; ++iteration) {
        for (uint32_t op = 0; op < NUM_OPS; ++op) {
            const DispatchResult result = dispatch_tailed_op(vigil, iteration, op, TailGift::given);
            CRUCIBLE_FATAL_INVARIANT(result.is_compiled() && "a new eps and a new lr replay as a match");
        }
        CRUCIBLE_FATAL_INVARIANT(bound_at(vigil, 4) == ::fixy::bit_cast<int64_t>(fused_of(iteration).eps));
        CRUCIBLE_FATAL_INVARIANT(bound_at(vigil, 6) == ::fixy::bit_cast<int64_t>(fused_of(iteration).lr));
    }
    CRUCIBLE_FATAL_INVARIANT(vigil.diverged_count() == 0);
    CRUCIBLE_FATAL_INVARIANT(vigil.compiled_iterations() == compiled_before + 4);
    {
        const VigilFgCtx fg = vigil.mint_producer_context();
        CRUCIBLE_FATAL_INVARIANT(!vigil.op_record_stack(fg).has_live_tail() && "the dispatch took each tail");
        CRUCIBLE_FATAL_INVARIANT(vigil.scalar_tail_overflows(fg) == 0);
    }
    ::fixy::check::pass(kTest, "  test_dispatch_binds_each_scalar_of_a_tail: PASSED\n");
}

// A data scalar past the kTailValueCapacity scalars of a tail folds its value
// into the digest, and the Vigil counts it.
void test_a_data_scalar_past_the_tail_is_counted() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    ScalarArgs<true> args{};
    for (uint32_t index = 0; index < 4 + crucible::kTailValueCapacity + 2; ++index)
        args.push(int64_t{index}, ScalarType2::FLOAT, ScalarRole::DATA);
    CRUCIBLE_FATAL_INVARIANT(args.tail.size() == crucible::kTailValueCapacity && args.folded_data == 2);
    const VigilFgCtx fg = vigil.mint_producer_context();
    crucible::vessel::give_scalar_tail(vigil.op_record_stack(fg), args, TensorOverflow{});
    CRUCIBLE_FATAL_INVARIANT(vigil.scalar_tail_overflows(fg) == 2);
    const ScalarTail taken = vigil.op_record_stack(fg).take_live_tail();
    CRUCIBLE_FATAL_INVARIANT(taken.size() == crucible::kTailValueCapacity);
    ::fixy::check::pass(kTest, "  test_a_data_scalar_past_the_tail:  PASSED\n");
}

namespace {

// The model of the forwards of LongForwards, and the ops of the loop after its fused
// op, which end each of them.
constexpr IterationDetector::ModelNumber kLongModel{0};
constexpr uint32_t kLastOps = NUM_OPS - kFusedOp - 1;

// Marked forwards that repeat one op of the loop many times.
struct LongForwards {
    Vigil vigil;
    uint32_t iteration = 0;

    // Runs one forward of count ops at the index of the loop and of the ops of the
    // loop after the fused one, and then one op between two forwards, whose flush
    // covers the exit.  Gives the count of the ops of the forward that the ring took.
    //
    // The flushes inside the forward keep the trace ring far from full on each host.
    // They release no tail and no record of the forward, which the detect stage holds
    // until the exit.
    uint64_t run(uint32_t op_index, uint32_t count) {
        const uint64_t before = vigil.ring_total_produced();
        enter_and_give(op_index, count);
        for (uint32_t op = kFusedOp + 1; op < NUM_OPS; ++op)
            (void)dispatch_tailed_op(vigil, iteration, op, TailGift::given);
        vigil.mark_forward_exit(vigil.mint_producer_context(), kLongModel, ForwardExit::returned);
        const uint64_t taken = vigil.ring_total_produced() - before;
        ++iteration;
        (void)dispatch_tailed_op(vigil, iteration, 0, TailGift::given);
        flush();
        return taken;
    }

    // Runs one forward of count tailed ops and no other op, with no op and no flush
    // after its exit.  Gives the count of its ops that the ring took.
    uint64_t run_tailed_only(uint32_t count) {
        const uint64_t before = vigil.ring_total_produced();
        enter_and_give(kFusedOp, count);
        vigil.mark_forward_exit(vigil.mint_producer_context(), kLongModel, ForwardExit::returned);
        ++iteration;
        return vigil.ring_total_produced() - before;
    }

    // The entry of a forward and count ops at the index of the loop.
    void enter_and_give(uint32_t op_index, uint32_t count) {
        constexpr uint32_t kOpsPerFlush = 4096;
        vigil.mark_forward_entry(vigil.mint_producer_context(), kLongModel);
        for (uint32_t op = 0; op < count; ++op) {
            (void)vigil.take_entry_marks(vigil.mint_producer_context());
            (void)dispatch_tailed_op(vigil, iteration, op_index, TailGift::given);
            if (op % kOpsPerFlush == kOpsPerFlush - 1) flush();
        }
    }

    // Waits until the pipeline released the records of each op, and their tails with
    // them.  No op and no flush asks for it, so only the exit of the last forward can.
    void wait_until_released() {
        uint64_t spins = 0;
        while (vigil.meta_log_size().peek() != 0) {
            CRUCIBLE_FATAL_INVARIANT(++spins < 100000000 && "the exit of the forward released no op of it");
            CRUCIBLE_SPIN_PAUSE;
        }
    }

    // Two short forwards that lose no op give a region.
    void expect_a_region_of_short_forwards() {
        for (uint32_t forward = 0; forward < 2; ++forward) {
            CRUCIBLE_FATAL_INVARIANT(run(kFusedOp, 1) == 1 + kLastOps);
            CRUCIBLE_FATAL_INVARIANT(!vigil.has_forward_with_refused_ops());
        }
        CRUCIBLE_FATAL_INVARIANT(has_region() && "two equal forwards that lose no op give a region");
    }

    void flush() { CRUCIBLE_FATAL_INVARIANT(vigil.flush(kTest).is_ok()); }
    [[nodiscard]] bool has_region() {
        return bool{vigil.find_region_of_model(vigil.mint_producer_context(), kLongModel)};
    }
};

}  // namespace

// A forward holds each of its tails until its exit, so a forward with more tailed
// ops than the tail ring has records loses the last ones, at each pace of the
// program.  The Vigil counts each lost op.  Two such forwards lose the same ops and
// record equal streams, and no region holds a forward that misses ops.
void test_a_forward_with_a_refused_op_gets_no_region() {
    constexpr uint32_t kLostOps = 8;
    LongForwards forwards{crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {})};
    for (uint32_t forward = 1; forward <= 3; ++forward) {
        CRUCIBLE_FATAL_INVARIANT(forwards.run(kFusedOp, MetaLog::TAIL_CAPACITY + kLostOps)
                                 == MetaLog::TAIL_CAPACITY + kLastOps);
        CRUCIBLE_FATAL_INVARIANT(forwards.vigil.meta_log_figures().refused_tails == uint64_t{forward} * kLostOps);
        CRUCIBLE_FATAL_INVARIANT(forwards.vigil.has_forward_with_refused_ops());
        CRUCIBLE_FATAL_INVARIANT(!forwards.has_region() && "a region holds a forward that misses ops");
    }
    CRUCIBLE_FATAL_INVARIANT(forwards.vigil.ring_drops() == 0 && forwards.vigil.meta_log_figures().refused_ops == 0);
    forwards.expect_a_region_of_short_forwards();
    ::fixy::check::pass(kTest, "  test_a_forward_with_a_refused_op: PASSED\n");
}

// The exit of a forward frees the tail ring that the forward filled, with no op after
// the exit.  Else the full ring refuses each later op with a tail, and a program that
// gives no other op records nothing more.  A forward whose ops the ring takes frees
// it in the same way.
void test_an_exit_frees_a_full_tail_ring() {
    constexpr uint32_t kLostOps = 8;
    LongForwards forwards{crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {})};
    for (uint32_t forward = 1; forward <= 2; ++forward) {
        CRUCIBLE_FATAL_INVARIANT(forwards.run_tailed_only(MetaLog::TAIL_CAPACITY + kLostOps) == MetaLog::TAIL_CAPACITY);
        CRUCIBLE_FATAL_INVARIANT(forwards.vigil.meta_log_figures().refused_tails == uint64_t{forward} * kLostOps);
        forwards.wait_until_released();
    }
    CRUCIBLE_FATAL_INVARIANT(forwards.run_tailed_only(MetaLog::TAIL_CAPACITY) == MetaLog::TAIL_CAPACITY);
    CRUCIBLE_FATAL_INVARIANT(!forwards.vigil.has_forward_with_refused_ops());
    forwards.wait_until_released();
    ::fixy::check::pass(kTest, "  test_an_exit_frees_a_full_tail_ring: PASSED\n");
}

// The metadata log also holds the records of a forward until its exit.  A log of the
// smallest budget has no room for the records of the last ops of a longer forward.
// The ring takes those ops with no records, so only the count of the log shows them.
void test_a_forward_with_refused_records_gets_no_region() {
    constexpr uint32_t kPlainOp = 1;
    constexpr uint32_t kRecordsOfOp = 2;
    constexpr uint32_t kOps = MetaLog::MIN_CAPACITY / kRecordsOfOp + 8;
    Vigil::Config config{};
    config.meta_log_budget = ::fixy::ByteCount{MetaLog::MIN_CAPACITY * sizeof(TensorMeta)};
    LongForwards forwards{
        crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, std::move(config))};
    CRUCIBLE_FATAL_INVARIANT(forwards.vigil.meta_log_figures().capacity == MetaLog::MIN_CAPACITY);
    for (uint32_t forward = 0; forward < 2; ++forward) {
        const uint64_t refused_before = forwards.vigil.meta_log_figures().refused_ops;
        CRUCIBLE_FATAL_INVARIANT(forwards.run(kPlainOp, kOps) == kOps + kLastOps);
        CRUCIBLE_FATAL_INVARIANT(forwards.vigil.meta_log_figures().refused_ops > refused_before);
        CRUCIBLE_FATAL_INVARIANT(forwards.vigil.has_forward_with_refused_ops() && !forwards.has_region());
    }
    CRUCIBLE_FATAL_INVARIANT(forwards.vigil.ring_drops() == 0 && forwards.vigil.meta_log_figures().refused_tails == 0);
    forwards.expect_a_region_of_short_forwards();
    ::fixy::check::pass(kTest, "  test_a_forward_with_refused_records: PASSED\n");
}

// The region holds the tail of the fused op, and a live fused op gives no
// tail: the bind has no value for a scalar of the tail, and the process ends.
void test_an_op_of_a_tail_with_no_live_tail_is_refused(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
            record_and_activate(vigil, TailGift::given);
            for (uint32_t op = 0; op <= kFusedOp; ++op)
                static_cast<void>(dispatch_tailed_op(vigil, 4, op, TailGift::withheld));
        },
        ::fixy::TextView{"a region op binds a scalar of a tail, and the live op has no tail"});
    ::fixy::check::pass(test, "  test_an_op_of_a_tail_with_no_live_tail: PASSED\n");
}

// The region holds no tail, because the recording gave none, and a live fused
// op gives a tail: the region binds none of its scalars, and the process ends.
void test_a_live_tail_that_the_region_does_not_bind_is_refused(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
            record_and_activate(vigil, TailGift::withheld);
            for (uint32_t op = 0; op <= kFusedOp; ++op)
                static_cast<void>(dispatch_tailed_op(vigil, 4, op, TailGift::given));
        },
        ::fixy::TextView{"foundation: fatal invariant failed: tail_binds == tail.data_count()"});
    ::fixy::check::pass(test, "  test_a_live_tail_that_the_region_does_not_bind: PASSED\n");
}

// A second tail before the dispatch of the first ends the process: the op
// before it left its tail, and each later pairing would slip.
void test_a_second_live_tail_is_refused(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
            give_tail(vigil, fused_of(0));
            give_tail(vigil, fused_of(1));
        },
        ::fixy::TextView{"foundation: fatal invariant failed: !has_live_tail()"});
    ::fixy::check::pass(test, "  test_a_second_live_tail_is_refused: PASSED\n");
}

}  // namespace test_vigil_dispatch
