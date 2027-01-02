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
//
// The program also fills the tail ring, the trace ring and the metadata log of a
// Vigil.  For the tail ring, it holds the build stage of the pipeline at a gate
// (GraphGate).

#include "vigil_dispatch.h"

#include <crucible/ScalarTail.h>
#include <crucible/TraceGraph.h>
#include <crucible/Vigil.h>
#include "../vessel/torch/entry_slots.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/Time.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>
#include "vigil_harness.h"

#include <cstdint>
#include <utility>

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
    // The fused op of the iteration of the activation ran before it, and the alignment kept
    // the scalars of its tail.
    CRUCIBLE_FATAL_INVARIANT(bound_at(vigil, 4) == ::fixy::bit_cast<int64_t>(fused_of(3).eps));
    CRUCIBLE_FATAL_INVARIANT(bound_at(vigil, 6) == ::fixy::bit_cast<int64_t>(fused_of(3).lr));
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

// While the Vigil watches the outputs, each op takes the dispatch of an op with a tail.  An
// op with no tail after the fused op finds the bytes of its tail in the slot, and replays as
// an op with none.  The record and the replay end each tail, and a give of no scalar gives none.
void test_an_op_after_a_tail_has_no_tail() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    const auto has_live_tail = [&vigil] {
        const VigilFgCtx fg = vigil.mint_producer_context();
        return vigil.op_record_stack(fg).has_live_tail();
    };
    record_tailed_ops(vigil, 0, kFusedOp + 1, TailGift::given);
    CRUCIBLE_FATAL_INVARIANT(!has_live_tail() && "the record took the tail");
    record_tailed_ops(vigil, 0, NUM_OPS, TailGift::given);
    record_tailed_ops(vigil, 1, NUM_OPS, TailGift::given);
    record_tailed_ops(vigil, 2, IterationDetector::K, TailGift::given);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    for (uint32_t op = 0; op < NUM_OPS; ++op)
        static_cast<void>(dispatch_tailed_op(vigil, 3, op, TailGift::given));
    vigil.start_output_watch(vigil.mint_producer_context());
    for (uint32_t iteration = 4; iteration < 6; ++iteration) {
        for (uint32_t op = 0; op < NUM_OPS; ++op) {
            const DispatchResult result = dispatch_tailed_op(vigil, iteration, op, TailGift::given);
            CRUCIBLE_FATAL_INVARIANT(result.is_compiled() && !has_live_tail());
        }
        CRUCIBLE_FATAL_INVARIANT(bound_at(vigil, 4) == ::fixy::bit_cast<int64_t>(fused_of(iteration).eps));
    }
    vigil.end_output_watch(vigil.mint_producer_context());
    CRUCIBLE_FATAL_INVARIANT(vigil.diverged_count() == 0);
    crucible::vessel::give_scalar_tail(vigil.op_record_stack(vigil.mint_producer_context()), ScalarArgs<true>{},
                                       TensorOverflow{});
    CRUCIBLE_FATAL_INVARIANT(!has_live_tail());
    ::fixy::check::pass(kTest, "  test_an_op_after_a_tail_has_no_tail: PASSED\n");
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
    // The flushes inside the forward keep the trace ring and the tail ring far from full
    // on each host.  They release no record of the forward, because the detect stage
    // holds its ops until the exit.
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

    // Runs one iteration of an optimizer step with no forward: count ops at the index of
    // the fused op, and then the ops of the loop after it.  Gives true when the ring took
    // each of them.
    bool run_step(uint32_t count) {
        const uint64_t before = vigil.ring_total_produced();
        vigil.mark_iteration_entry(vigil.mint_producer_context());
        give(kFusedOp, count);
        for (uint32_t op = kFusedOp + 1; op < NUM_OPS; ++op)
            (void)dispatch_tailed_op(vigil, iteration, op, TailGift::given);
        const bool is_whole = vigil.ring_total_produced() - before == count + kLastOps;
        ++iteration;
        flush();
        return is_whole;
    }

    // The entry of a forward and count ops at the index of the loop.
    void enter_and_give(uint32_t op_index, uint32_t count) {
        vigil.mark_forward_entry(vigil.mint_producer_context(), kLongModel);
        give(op_index, count);
    }

    // Gives the op at the index of the loop count times, each with its tail.  The op is
    // built one time.
    void give(uint32_t op_index, uint32_t count) {
        constexpr uint32_t kOpsPerFlush = 4096;
        const OpData repeated = make_tailed_op(iteration, op_index, fused_of(iteration));
        for (uint32_t op = 0; op < count; ++op) {
            (void)vigil.take_entry_marks(vigil.mint_producer_context());
            if (op_index == kFusedOp) give_tail(vigil, fused_of(iteration));
            (void)crucible::test::dispatch_synthetic(vigil, repeated.entry, repeated.metas, repeated.n_metas);
            if (op % kOpsPerFlush == kOpsPerFlush - 1) flush();
        }
    }

    // True when no ring and no log refused a part of an op.
    [[nodiscard]] bool has_lost_nothing() const {
        const auto figures = vigil.meta_log_figures();
        return vigil.ring_drops() == 0 && figures.refused_ops == 0 && figures.refused_tails == 0;
    }

    // True when the pipeline published a region, also one that the Vigil took.
    [[nodiscard]] bool has_any_region() const {
        return vigil.has_pending_region() || vigil.is_compiled() || vigil.compiled_iterations() != 0
            || vigil.diverged_count() != 0;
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

// The gate in front of the build of a graph.  The build stage calls build_trace_graph
// (crucible/TraceGraph.h) one time for each region, and the program links with a wrapper of that
// function, which passes the gate first.  While the gate is shut, the stage waits in the wrapper.
class GraphGate final {
public:
    GraphGate() = delete("the program has one gate");

    static void shut() noexcept {
        is_stage_waiting_.store_release(false);
        is_shut_.store_release(true);
    }
    static void open() noexcept { is_shut_.store_release(false); }

    // Returns when the build stage waits at the gate.  Until open(), it then receives no message.
    static void wait_for_the_stage() noexcept {
        while (!is_stage_waiting_.load_acquire())
            pause_();
    }

    // The way of the build stage through the gate, and then the build.
    template <class Build>
    [[nodiscard]] static auto build_behind(Build const& build) -> decltype(build()) {
        while (is_shut_.load_acquire()) {
            is_stage_waiting_.store_release(true);
            pause_();
        }
        return build();
    }

private:
    static void pause_() noexcept {
        constexpr uint64_t kPollNanos = 100000;
        static_cast<void>(::fixy::time::mint_bounded_sleep<kPollNanos>(kTest).sleep_for(kPollNanos));
    }

    alignas(64) static constinit inline ::fixy::Atomic<bool> is_shut_{false};
    alignas(64) static constinit inline ::fixy::Atomic<bool> is_stage_waiting_{false};
};

// A Vigil whose tail ring gets full, because its build stage waits at the gate.
//
// The pipeline releases a tail when the build stage received the message that brings its floor
// (crucible/CopiedFloors.h).  A stage at the gate receives no message, so the ring keeps each
// tail.  The drain stage and the detect stage go on, so the trace ring gets empty.
//
// The configuration permits no pause, so an op that finds a full ring is refused for good.
class HeldTails final {
public:
    HeldTails()
        : vigil_{crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()},
                                      Vigil::Config{.longest_pause = crucible::RecordPauses::Time{0}})} {
        // The first forward of a model gives no region, so the next one is the first to hold.
        record_held_forward_();
    }

    [[nodiscard]] Vigil& vigil() noexcept { return vigil_; }

    // Shuts the gate, records the forward whose graph the build stage then holds, and records, in a
    // new forward of the model, as many tailed ops as the tail ring holds.  The trace ring is empty
    // before them, so it has room for each one at each pace of the pipeline.  Until the gate opens,
    // each tailed op after them finds a full tail ring.
    void fill_the_tail_ring(IterationDetector::ModelNumber model) {
        flush();
        GraphGate::shut();
        record_held_forward_();
        GraphGate::wait_for_the_stage();
        wait_for_an_empty_trace_ring();
        enter_forward(model);
        CRUCIBLE_FATAL_INVARIANT(record_tailed(MetaLog::TAIL_CAPACITY) == MetaLog::TAIL_CAPACITY
                                 && "the rings have room for each op");
        // The trace ring holds no more ops than these.  A drain stage that got no CPU since the
        // first of them took none, and the ring would then refuse the next op.
        static_assert(TraceRing::CAPACITY == MetaLog::TAIL_CAPACITY);
        wait_for_an_empty_trace_ring();
    }

    // Records ops with no tensor in the open forward until the trace ring refuses one, and
    // gives the count of the ops that it took.
    [[nodiscard]] uint32_t fill_the_trace_ring() {
        uint32_t taken = 0;
        while (record_op(bare_))
            ++taken;
        return taken;
    }

    void enter_forward(IterationDetector::ModelNumber model) {
        vigil_.mark_forward_entry(vigil_.mint_producer_context(), model);
    }

    // Records count ops of the open forward, each with its tail, and gives the count of the
    // ops that the rings took.  A refused op counts one time, at the ring that refused it,
    // and a taken op counts at no ring.
    uint32_t record_tailed(uint32_t count) {
        const uint64_t produced = vigil_.ring_total_produced();
        const uint64_t refused = count_refused_();
        (void)vigil_.take_entry_marks(vigil_.mint_producer_context());
        const uint32_t taken = crucible::test::with_synthetic_op(
            tailed_.entry, tailed_.metas, tailed_.n_metas, [this, count](ValidatedOp const& op) noexcept {
                uint32_t kept = 0;
                for (uint32_t given = 0; given < count; ++given) {
                    vigil_.op_record_stack(vigil_.mint_producer_context()).give_live_tail(tail_);
                    if (vigil_.record_op(op)) ++kept;
                }
                return kept;
            });
        lost_ += count - taken;
        CRUCIBLE_FATAL_INVARIANT(vigil_.ring_total_produced() - produced == taken);
        CRUCIBLE_FATAL_INVARIANT(count_refused_() - refused == count - taken
                                 && "a refused op counts one time, at the ring that refused it");
        return taken;
    }

    // Records one op with no tail in the open forward.  False when the trace ring refused it,
    // and the ring then counts it one time.
    template <class Op>
    [[nodiscard]] bool record_op(Op const& op) {
        const uint64_t refused = vigil_.ring_drops();
        (void)vigil_.take_entry_marks(vigil_.mint_producer_context());
        const bool is_taken = crucible::test::record_synthetic(vigil_, op.entry, op.metas, op.n_metas);
        CRUCIBLE_FATAL_INVARIANT(vigil_.ring_drops() - refused == (is_taken ? 0 : 1));
        lost_ += is_taken ? 0 : 1;
        return is_taken;
    }

    // Records one op with no tail in the open forward.  A full tail ring takes it.
    void record_plain() { CRUCIBLE_FATAL_INVARIANT(record_op(plain_)); }

    // The exit of the open forward of the model.  A forward that lost an op is not whole, and
    // the front end learns it.  True for a whole forward.
    bool exit_forward(IterationDetector::ModelNumber model) {
        const bool is_whole = lost_ == 0;
        lost_ = 0;
        vigil_.mark_forward_exit(vigil_.mint_producer_context(), model, ForwardExit::returned);
        CRUCIBLE_FATAL_INVARIANT(vigil_.meta_log_figures().refused_ops == 0 && "the log has room for each record");
        CRUCIBLE_FATAL_INVARIANT(vigil_.has_forward_with_refused_ops() == !is_whole);
        return is_whole;
    }

    // The exit of the open forward, after which the model ends.  The next forward is one of
    // another model with the same number, so its entry activates no region of this one, and
    // it records each op.
    bool end_forward(IterationDetector::ModelNumber model) {
        const bool is_whole = exit_forward(model);
        vigil_.forget_model(vigil_.mint_producer_context(), model);
        return is_whole;
    }

    void wait_for_an_empty_trace_ring() const {
        while (vigil_.ring_size().peek() != 0)
            CRUCIBLE_SPIN_PAUSE;
    }

    void flush() { CRUCIBLE_FATAL_INVARIANT(vigil_.flush(kTest).is_ok()); }

    // True when the pipeline published a region of the model.
    [[nodiscard]] bool has_region_of(IterationDetector::ModelNumber model) {
        return bool{vigil_.find_region_of_model(vigil_.mint_producer_context(), model)};
    }

    // The iterations of the held forwards: each one after the first equals the one before it.
    [[nodiscard]] uint32_t held_iterations() const noexcept { return held_forwards_ - 1; }

private:
    static constexpr IterationDetector::ModelNumber kHeldModel{11};

    // An op with no tensor, which records in the least time.
    [[nodiscard]] static OpData make_bare_op_() noexcept {
        OpData bare = make_op(0, 0);
        bare.entry.num_outputs = 0;
        bare.n_metas = 0;
        return bare;
    }
    [[nodiscard]] static OpData make_bare_tailed_op_() {
        OpData bare = make_tailed_op(0, kFusedOp, fused_of(0));
        bare.entry.num_inputs = 0;
        bare.entry.num_outputs = 0;
        bare.n_metas = 0;
        return bare;
    }

    // Records one held forward.  Only the second one of a Vigil comes to the gate, so a Vigil can
    // fill its tail ring one time.  The first gives no region.  A later one is equal to the
    // second, so the build stage makes no graph for it (crucible/RegionBase.h).
    void record_held_forward_() {
        enter_forward(kHeldModel);
        for (uint32_t op = 0; op < NUM_OPS; ++op)
            CRUCIBLE_FATAL_INVARIANT(record_op(make_op(0, op)) && "the trace ring has room for each op");
        CRUCIBLE_FATAL_INVARIANT(end_forward(kHeldModel));
        ++held_forwards_;
    }

    // The ops that the two rings refused.
    [[nodiscard]] uint64_t count_refused_() const {
        return vigil_.ring_drops() + vigil_.meta_log_figures().refused_tails;
    }

    Vigil vigil_;
    OpData const tailed_ = make_bare_tailed_op_();
    OpData const plain_ = make_tailed_op(0, kFusedOp + 1, fused_of(0));
    OpData const bare_ = make_bare_op_();
    ScalarTail const tail_ = crucible::vessel::tail_of_scalars(fused_args(fused_of(0)), TensorOverflow{});
    // The ops of the open forward that a ring refused.
    uint32_t lost_ = 0;
    uint32_t held_forwards_ = 0;
};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[linker-wrap-graph-build]: the linker wrap of the build of a graph holds the build stage at the gate of a test")
extern "C" {
TraceGraphBuild
__real__ZN8crucible17build_trace_graphEN10foundation4core5AllocERNS0_5alloc5EpochINS3_7EpochOfINS_12TraceScratch5ArenaEEEEENS3_9EpochSlotINS_10TraceGraphES8_EENS_15TraceGraphShapeENS1_4ViewIKNS_4EdgeELm18446744073709551615EEE(
    ::foundation::effects::Alloc alloc, TraceScratch::Epoch& epoch, TraceGraphSlot slot, TraceGraphShape shape,
    ::fixy::View<const Edge> edges);
TraceGraphBuild
__wrap__ZN8crucible17build_trace_graphEN10foundation4core5AllocERNS0_5alloc5EpochINS3_7EpochOfINS_12TraceScratch5ArenaEEEEENS3_9EpochSlotINS_10TraceGraphES8_EENS_15TraceGraphShapeENS1_4ViewIKNS_4EdgeELm18446744073709551615EEE(
    ::foundation::effects::Alloc alloc, TraceScratch::Epoch& epoch, TraceGraphSlot slot, TraceGraphShape shape,
    ::fixy::View<const Edge> edges);

TraceGraphBuild
__wrap__ZN8crucible17build_trace_graphEN10foundation4core5AllocERNS0_5alloc5EpochINS3_7EpochOfINS_12TraceScratch5ArenaEEEEENS3_9EpochSlotINS_10TraceGraphES8_EENS_15TraceGraphShapeENS1_4ViewIKNS_4EdgeELm18446744073709551615EEE(
    ::foundation::effects::Alloc alloc, TraceScratch::Epoch& epoch, TraceGraphSlot slot, TraceGraphShape shape,
    ::fixy::View<const Edge> edges) {
    return GraphGate::build_behind([&alloc, &epoch, &slot, &shape, &edges] {
        return __real__ZN8crucible17build_trace_graphEN10foundation4core5AllocERNS0_5alloc5EpochINS3_7EpochOfINS_12TraceScratch5ArenaEEEEENS3_9EpochSlotINS_10TraceGraphES8_EENS_15TraceGraphShapeENS1_4ViewIKNS_4EdgeELm18446744073709551615EEE(
            alloc, epoch, std::move(slot), shape, edges);
    });
}
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The pipeline copies each tail out of the tail ring with the batch of its op, so an
// open forward can have more tailed ops than the ring has records.  The recording loses
// none of them, and two equal forwards give a region.
//
// The flushes keep the ring from filling at each pace of the host.
// test_a_refused_tail_counts_and_asks_the_drain_stage fills the ring.
void test_a_forward_with_more_tails_than_the_ring_gets_a_region() {
    constexpr uint32_t kOps = MetaLog::TAIL_CAPACITY + 8;
    LongForwards forwards{crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {})};
    for (uint32_t forward = 0; forward < 2; ++forward) {
        CRUCIBLE_FATAL_INVARIANT(forwards.run(kFusedOp, kOps) == kOps + kLastOps);
        CRUCIBLE_FATAL_INVARIANT(!forwards.vigil.has_forward_with_refused_ops());
    }
    CRUCIBLE_FATAL_INVARIANT(forwards.has_lost_nothing());
    CRUCIBLE_FATAL_INVARIANT(forwards.has_region() && "two equal forwards that lose no op give a region");
    ::fixy::check::pass(kTest, "  test_a_forward_with_more_tails:   PASSED\n");
}

// The detect stage holds the ops of two optimizer steps, and the two can have more tailed
// ops than the tail ring has records.  Each step records in full, and equal steps give a
// region.
void test_steps_with_more_tails_than_the_ring_give_a_region() {
    constexpr uint32_t kOps = 40000;
    static_assert(2 * kOps > MetaLog::TAIL_CAPACITY);
    LongForwards steps{crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {})};
    CRUCIBLE_FATAL_INVARIANT(steps.run_step(kOps));
    CRUCIBLE_FATAL_INVARIANT(steps.run_step(kOps));
    static_cast<void>(steps.run_step(kOps));
    CRUCIBLE_FATAL_INVARIANT(steps.has_lost_nothing());
    CRUCIBLE_FATAL_INVARIANT(steps.has_any_region() && "equal steps that lose no op give a region");
    ::fixy::check::pass(kTest, "  test_steps_with_more_tails:       PASSED\n");
}

// A full tail ring refuses an op.  The Vigil counts it one time, and the front end learns that
// the forward is not whole (HeldTails::record_tailed and HeldTails::end_forward).
//
// A refused tail with an empty trace ring also asks the drain stage, so the stage brings the
// gap to the detect stage with no later op (Vigil::ask_drain_at_gap_).  Only the recorder
// wakes the drain here, and a refused op publishes nothing.  So a wake that the refused op
// paid is the ask.  The op with no tail moves the stream past the last gap.  In the pause, the
// drain takes that op and parks for the next one.  A drain that runs late gets a new try, and
// the ring stays full for each try.
//
// The ring is still full after the ask.  Two short forwards then lose the same op, so their
// recorded ops are equal, and the detector takes no iteration from them.  The forward with the
// full ring is one of another model, so it is no iteration either.
void test_a_refused_tail_counts_and_asks_the_drain_stage() {
    constexpr auto kNondet = ::foundation::effects::testing::test().nondet;
    constexpr IterationDetector::ModelNumber kLongTailedModel{9};
    constexpr IterationDetector::ModelNumber kShortModel{10};
    constexpr uint32_t kMostTries = 1000;
    constexpr uint64_t kPauseNanos = 3000000;
    const auto pause = ::fixy::time::mint_bounded_sleep<kPauseNanos>(kTest);
    HeldTails held{};
    held.fill_the_tail_ring(kLongTailedModel);
    bool is_asked = false;
    uint32_t tries = 0;
    for (; tries < kMostTries && !is_asked; ++tries) {
        held.record_plain();
        held.wait_for_an_empty_trace_ring();
        static_cast<void>(pause.sleep_for(kPauseNanos));
        const uint32_t wakes = held.vigil().drain_wakes(kNondet);
        CRUCIBLE_FATAL_INVARIANT(held.record_tailed(1) == 0 && "a held build stage gives a tail back");
        is_asked = held.vigil().drain_wakes(kNondet) == wakes + 1;
    }
    CRUCIBLE_FATAL_INVARIANT(is_asked && "no refused tail asked the drain stage");
    CRUCIBLE_FATAL_INVARIANT(!held.end_forward(kLongTailedModel) && "a forward that lost an op is whole");

    for (uint32_t forward = 0; forward < 2; ++forward) {
        held.enter_forward(kShortModel);
        held.record_plain();
        CRUCIBLE_FATAL_INVARIANT(held.record_tailed(1) == 0 && "a held build stage gives a tail back");
        CRUCIBLE_FATAL_INVARIANT(!held.end_forward(kShortModel) && "a forward that lost an op is whole");
    }
    GraphGate::open();
    held.flush();
    CRUCIBLE_FATAL_INVARIANT(held.vigil().bg_iterations_completed() == held.held_iterations()
                             && "a forward that misses an op is an iteration");
    ::fixy::check::pass(kTest, "  test_a_refused_tail:              PASSED ({} tries)\n", tries);
}

// A full trace ring refuses an op.  The Vigil counts each refused op one time, and the front end
// learns that the forward is not whole (HeldTails::record_op and HeldTails::exit_forward).
//
// The forward runs in a child process.  Only the thread that forks goes on there, so no stage of
// the pipeline takes an op, and the ring holds exactly its capacity.  The flush before the fork
// leaves it empty.  test_background_thread_refused_ops shows that two such forwards give no region.
void test_a_full_trace_ring_tells_the_front_end() {
    constexpr IterationDetector::ModelNumber kCutModel{12};
    HeldTails held{};
    held.flush();
    const auto cut_a_forward = [&held]() noexcept {
        held.enter_forward(kCutModel);
        CRUCIBLE_FATAL_INVARIANT(held.fill_the_trace_ring() == TraceRing::CAPACITY);
        CRUCIBLE_FATAL_INVARIANT(!held.record_op(make_op(0, 0)) && "the ring stays full");
        CRUCIBLE_FATAL_INVARIANT(!held.exit_forward(kCutModel) && "a forward that lost two ops is whole");
    };
    const ::fixy::process::ChildReport report =
        ::fixy::process::wait(::fixy::process::spawn_child(kTest, cut_a_forward).expect("the test starts a child"))
            .expect("the test waits for its child");
    if (!report.is_exit_with(0)) ::fixy::report(::fixy::Sink::Err, "the child wrote:\n{}\n", report.output());
    CRUCIBLE_FATAL_INVARIANT(report.is_exit_with(0));

    // The parent lost no op, and its pipeline goes on.
    CRUCIBLE_FATAL_INVARIANT(held.vigil().ring_drops() == 0);
    for (uint32_t forward = 0; forward < 2; ++forward) {
        held.enter_forward(kCutModel);
        for (uint32_t op = 0; op < NUM_OPS; ++op)
            CRUCIBLE_FATAL_INVARIANT(held.record_op(make_op(0, op)));
        CRUCIBLE_FATAL_INVARIANT(held.exit_forward(kCutModel));
        held.flush();
    }
    CRUCIBLE_FATAL_INVARIANT(held.has_region_of(kCutModel) && "two equal forwards that lose no op give a region");
    ::fixy::check::pass(kTest, "  test_a_full_trace_ring:           PASSED\n");
}

// The metadata log also holds the records of a forward until its exit.  A log of the
// smallest budget has no room for the records of a longer forward.  The recording still loses
// no op, because the detect stage lets go of the first ops of the forward and the program waits
// for their room.  But the forward gives no region.
void test_a_forward_past_the_log_gets_no_region() {
    constexpr uint32_t kPlainOp = 1;
    constexpr uint32_t kRecordsOfOp = 2;
    constexpr uint32_t kOps = MetaLog::MIN_CAPACITY / kRecordsOfOp + 8;
    Vigil::Config config{};
    config.meta_log_budget = ::fixy::ByteCount{MetaLog::MIN_CAPACITY * sizeof(TensorMeta)};
    LongForwards forwards{
        crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, std::move(config))};
    CRUCIBLE_FATAL_INVARIANT(forwards.vigil.meta_log_figures().capacity == MetaLog::MIN_CAPACITY);
    for (uint32_t forward = 0; forward < 2; ++forward) {
        CRUCIBLE_FATAL_INVARIANT(forwards.run(kPlainOp, kOps) == kOps + kLastOps);
        CRUCIBLE_FATAL_INVARIANT(!forwards.vigil.has_forward_with_refused_ops() && !forwards.has_region());
        CRUCIBLE_FATAL_INVARIANT(forwards.vigil.has_forward_past_the_log());
    }
    CRUCIBLE_FATAL_INVARIANT(forwards.run(kPlainOp, kOps / 2) == kOps / 2 + kLastOps);
    CRUCIBLE_FATAL_INVARIANT(!forwards.vigil.has_forward_past_the_log());
    const Vigil::MetaLogFigures figures = forwards.vigil.meta_log_figures();
    CRUCIBLE_FATAL_INVARIANT(forwards.vigil.ring_drops() == 0 && figures.refused_ops == 0
                             && figures.refused_tails == 0);
    forwards.expect_a_region_of_short_forwards();
    ::fixy::check::pass(kTest, "  test_a_forward_past_the_log: PASSED\n");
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

// The same for an alignment.  The fused op of a first match gives its tail, and the match ends
// at a foreign op.  The fused op of the match that completes gives none.  The stream puts the
// two into one place of the notes, so a tail that stays there would give its old value.
void test_an_aligned_op_with_no_live_tail_is_refused(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
            for (const uint32_t iteration : ::fixy::FixedArray<uint32_t, 2>{0, 1})
                record_tailed_ops(vigil, iteration, NUM_OPS, TailGift::given);
            record_tailed_ops(vigil, 2, IterationDetector::K, TailGift::given);
            crucible::test::flush_and_wait_region_published(kTest, vigil);
            // An op of the loop that the head of the region does not have.
            constexpr uint32_t kForeign = NUM_OPS - 1;
            static_assert(kForeign >= K && kFusedOp + 1 < K);
            // A match of K - 1 ops and a match of one op make one turn of the notes.
            for (uint32_t op = 0; op + 1 < K; ++op)
                static_cast<void>(dispatch_tailed_op(vigil, 3, op, TailGift::given));
            static_cast<void>(dispatch_tailed_op(vigil, 3, kForeign, TailGift::given));
            static_cast<void>(dispatch_tailed_op(vigil, 3, 0, TailGift::given));
            static_cast<void>(dispatch_tailed_op(vigil, 3, kForeign, TailGift::given));
            for (uint32_t op = 0; op < K; ++op)
                static_cast<void>(dispatch_tailed_op(vigil, 4, op, TailGift::withheld));
        },
        ::fixy::TextView{"foundation: fatal invariant failed: tail_index.raw() < tail.size()"});
    ::fixy::check::pass(test, "  test_an_aligned_op_with_no_live_tail: PASSED\n");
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

#include "test_vigil_dispatch_ops.cpp"

int main() {
    using namespace test_vigil_dispatch;
    ::fixy::report(::fixy::Sink::Out, "test_vigil_dispatch_tails:\n");
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_an_op_of_a_tail_with_no_live_tail_is_refused(test);
    test_an_aligned_op_with_no_live_tail_is_refused(test);
    test_a_live_tail_that_the_region_does_not_bind_is_refused(test);
    test_a_second_live_tail_is_refused(test);
    test_dispatch_binds_each_scalar_of_a_tail();
    test_an_op_after_a_tail_has_no_tail();
    test_a_data_scalar_past_the_tail_is_counted();
    test_a_forward_with_more_tails_than_the_ring_gets_a_region();
    test_steps_with_more_tails_than_the_ring_give_a_region();
    test_a_refused_tail_counts_and_asks_the_drain_stage();
    test_a_full_trace_ring_tells_the_front_end();
    test_a_forward_past_the_log_gets_no_region();
    ::fixy::check::pass(kTest, "test_vigil_dispatch_tails: all tests passed\n");
    return 0;
}
