// The data scalars of a replayed region (ScalarRole of crucible/Types.h),
// driven through dispatch_op.  A loop whose step size changes at each
// iteration gets a region and replays it with no divergence, the replay binds
// the value of each data slot of the live op, and a changed structural scalar
// diverges.  The guard words come from compute_shape_hash of the vessel, so
// the Vigil sees the words that the record path gives.

#include "vigil_dispatch.h"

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

using crucible::vessel::ScalarArgs;

struct IterationTag {};
using Iteration = ::fixy::Id<IterationTag, uint32_t>;

// The op whose first scalar is the step size of the iteration, a data
// scalar, and whose second scalar is a dimension, a structural scalar.
constexpr uint32_t kStepOp = 2;
// The op whose one scalar is twice the step size, a data scalar.  Its index
// is K, so the alignment replays it.
constexpr uint32_t kScaleOp = K;
static_assert(kStepOp < K && kScaleOp < NUM_OPS);

// The scalars that the loop gives the two ops of an iteration.
struct LoopScalars {
    double step_size = 0.0;
    int64_t dimension = 1;
};

// The scalars of the iteration: the step size changes at each iteration, and
// the dimension stays.
[[nodiscard]] LoopScalars scalars_of(Iteration iter) {
    return LoopScalars{.step_size = 1e-3 * static_cast<double>(iter.raw() + 1), .dimension = 1};
}

// The bits of the step size of the iteration, as a slot holds them.
[[nodiscard]] int64_t step_bits(Iteration iter) { return ::fixy::bit_cast<int64_t>(scalars_of(iter).step_size); }

// The op of the loop at the index, with the scalars, and the guard word that
// the record path gives it.
[[nodiscard]] OpData make_scalar_op(Iteration iter, OpIndex op, LoopScalars scalars) {
    OpData d = make_op(iter.raw(), op.raw());
    ScalarArgs<false> slots{};
    if (op.raw() == kStepOp) {
        slots.push(::fixy::bit_cast<int64_t>(scalars.step_size), ScalarType2::FLOAT, ScalarRole::DATA);
        slots.push(scalars.dimension, ScalarType2::INT, ScalarRole::STRUCTURAL);
    } else if (op.raw() == kScaleOp) {
        slots.push(::fixy::bit_cast<int64_t>(2.0 * scalars.step_size), ScalarType2::FLOAT, ScalarRole::DATA);
    }
    crucible::vessel::write_scalar_slots(d.entry, slots);
    d.entry.shape_hash =
        crucible::vessel::compute_shape_hash(crucible::test::records_of(d.metas, d.entry.num_inputs), d.entry,
                                             OpDepth{}, crucible::EntryMarks::none, crucible::vessel::ListShape{});
    return d;
}

// Records count ops of the iteration.
void record_ops(Vigil& vigil, Iteration iter, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        const OpData d = make_scalar_op(iter, OpIndex{i}, scalars_of(iter));
        (void)crucible::test::record_synthetic(vigil, d.entry, d.metas, d.n_metas);
    }
}

// Dispatches op i of the iteration with the scalars.
[[nodiscard]] DispatchResult dispatch_scalar_op(Vigil& vigil, Iteration iter, OpIndex op, LoopScalars scalars) {
    const OpData d = make_scalar_op(iter, op, scalars);
    return crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
}

// The value of the data slot of the op that the replay bound last.
[[nodiscard]] int64_t bound_value_of(Vigil& vigil, OpIndex op) {
    const VigilFgCtx fg = vigil.mint_producer_context();
    return vigil
        .with_bound_scalars(fg,
                            [op](::fixy::View<const Vigil::BoundScalar> slots) noexcept {
                                for (const Vigil::BoundScalar& bound : slots) {
                                    if (bound.op == op) return ::fixy::some(bound.value);
                                }
                                return ::fixy::Option<int64_t>{::fixy::none};
                            })
        .expect("the region binds a data slot of the op");
}

}  // namespace

// The step size changes at each iteration, and the guard word of its op
// does not, so the detector finds the period and the region replays.  After
// each replayed op, its data slot holds the value of the live op of this
// iteration, and not the value of the recording.  On the old guard word, each
// step size gave its op another word: the loop had no period, and the wait
// for a region below failed at its bound.
void test_dispatch_binds_each_data_scalar() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    record_ops(vigil, Iteration{0}, NUM_OPS);
    record_ops(vigil, Iteration{1}, NUM_OPS);
    record_ops(vigil, Iteration{2}, IterationDetector::K);
    crucible::test::flush_and_wait_region_published(kTest, vigil);

    // The first K ops align, and the region activates at the last of them.
    const Iteration aligned{3};
    for (uint32_t i = 0; i < NUM_OPS; i++) {
        const DispatchResult result = dispatch_scalar_op(vigil, aligned, OpIndex{i}, scalars_of(aligned));
        CRUCIBLE_FATAL_INVARIANT(result.is_compiled() == (i >= K));
    }
    {
        const VigilFgCtx fg = vigil.mint_producer_context();
        const std::size_t slots = vigil.with_bound_scalars(
            fg, [](::fixy::View<const Vigil::BoundScalar> run) noexcept { return run.size(); });
        CRUCIBLE_FATAL_INVARIANT(slots == 2 && "the region has two data slots");
    }
    // The op of the scale replays, so its slot holds the value of this
    // iteration.  The op of the step size ran before the activation, and the
    // alignment kept its value.
    CRUCIBLE_FATAL_INVARIANT(bound_value_of(vigil, OpIndex{kScaleOp})
                             == ::fixy::bit_cast<int64_t>(2.0 * scalars_of(aligned).step_size));
    CRUCIBLE_FATAL_INVARIANT(bound_value_of(vigil, OpIndex{kStepOp}) == step_bits(aligned));

    const uint64_t compiled_before = vigil.compiled_iterations();
    for (uint32_t iteration = 4; iteration < 8; iteration++) {
        const Iteration iter{iteration};
        for (uint32_t i = 0; i < NUM_OPS; i++) {
            const DispatchResult result = dispatch_scalar_op(vigil, iter, OpIndex{i}, scalars_of(iter));
            CRUCIBLE_FATAL_INVARIANT(result.is_compiled() && "a new step size replays as a match");
            if (i == kStepOp) CRUCIBLE_FATAL_INVARIANT(bound_value_of(vigil, OpIndex{kStepOp}) == step_bits(iter));
        }
        CRUCIBLE_FATAL_INVARIANT(bound_value_of(vigil, OpIndex{kScaleOp})
                                 == ::fixy::bit_cast<int64_t>(2.0 * scalars_of(iter).step_size));
    }
    CRUCIBLE_FATAL_INVARIANT(vigil.diverged_count() == 0);
    CRUCIBLE_FATAL_INVARIANT(vigil.compiled_iterations() == compiled_before + 4);

    // A changed dimension is a structural scalar, so the op diverges, and the
    // ops before it still match.
    const Iteration changed{8};
    LoopScalars wide = scalars_of(changed);
    wide.dimension = 2;
    for (uint32_t i = 0; i < kStepOp; i++)
        CRUCIBLE_FATAL_INVARIANT(dispatch_scalar_op(vigil, changed, OpIndex{i}, wide).is_compiled());
    const DispatchResult diverged = dispatch_scalar_op(vigil, changed, OpIndex{kStepOp}, wide);
    CRUCIBLE_FATAL_INVARIANT(diverged.is_record() && diverged.status() == ReplayStatus::DIVERGED);
    CRUCIBLE_FATAL_INVARIANT(vigil.diverged_count() == 1);

    ::fixy::check::pass(kTest, "  test_dispatch_binds_each_data_scalar: PASSED\n");
}

// The foreground starts to align inside an iteration, at each op of it.  The ops up to the
// end of that iteration match nothing, and the head of the next iteration matches.  So the
// slot of the step size holds the value of the iteration that matched, and not the one of an
// op that the alignment read before.
void test_an_alignment_keeps_the_scalars_of_the_ops_that_it_matched() {
    for (uint32_t first = 1; first < NUM_OPS; ++first) {
        Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
        record_ops(vigil, Iteration{0}, NUM_OPS);
        record_ops(vigil, Iteration{1}, NUM_OPS);
        record_ops(vigil, Iteration{2}, IterationDetector::K);
        crucible::test::flush_and_wait_region_published(kTest, vigil);
        const Iteration cut{3};
        for (uint32_t i = first; i < NUM_OPS; i++)
            CRUCIBLE_FATAL_INVARIANT(!dispatch_scalar_op(vigil, cut, OpIndex{i}, scalars_of(cut)).is_compiled());
        const Iteration matched{4};
        for (uint32_t i = 0; i < K; i++)
            CRUCIBLE_FATAL_INVARIANT(
                !dispatch_scalar_op(vigil, matched, OpIndex{i}, scalars_of(matched)).is_compiled());
        CRUCIBLE_FATAL_INVARIANT(vigil.context().is_compiled());
        CRUCIBLE_FATAL_INVARIANT(bound_value_of(vigil, OpIndex{kStepOp}) == step_bits(matched));
    }
    ::fixy::check::pass(kTest, "  test_an_alignment_keeps_the_scalars_of_the_ops_that_it_matched: PASSED\n");
}

namespace {

// The count of the equal ops at the head of the loop of the next test.
constexpr uint32_t kEqualOps = 3;
static_assert(kEqualOps < K);

// The op of a loop that starts with kEqualOps equal ops.  Each op has one data scalar, the value.
[[nodiscard]] OpData make_op_after_equal_ones(uint32_t iteration, uint32_t place, int64_t value) {
    OpData d = make_op(iteration, place);
    const uint64_t word = place < kEqualOps ? 0 : place;
    d.entry.schema_hash = SchemaHash{0x2A0 + word};
    d.entry.shape_hash = ShapeHash{0x2B0 + word};
    d.entry.num_scalar_args = 1;
    d.entry.scalar_values.set(::fixy::index<0>(), value);
    d.entry.set_data_slots(DataSlots{}.with(ScalarSlot{::fixy::index<0>()}, ScalarRole::DATA));
    return d;
}

}  // namespace

// The region starts with three equal ops, and the stream gives more of them.  Each op past the
// third one is a mismatch, and the match goes on with the last three.  So the slots of the
// region hold the values of the last three equal ops, and not the ones of the first three.  The
// longest stream has as many ops as the alignment reads before it ends with no match.
void test_an_alignment_with_equal_first_ops_keeps_the_last_ones() {
    constexpr uint32_t kMostEqualOps = Vigil::alignment_bound(NUM_OPS) - (K - kEqualOps);
    static_assert(kMostEqualOps > kEqualOps + K, "the stream turns the ring of the notes at least one time");
    for (uint32_t equal_ops = kEqualOps; equal_ops <= kMostEqualOps; ++equal_ops) {
        Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
        for (uint32_t op = 0; op < 2 * NUM_OPS + IterationDetector::K; ++op) {
            const OpData d = make_op_after_equal_ones(op / NUM_OPS, op % NUM_OPS, 1);
            (void)crucible::test::record_synthetic(vigil, d.entry, d.metas, d.n_metas);
        }
        crucible::test::flush_and_wait_region_published(kTest, vigil);
        // The value of an op is its position in the stream, from 100.
        int64_t value = 100;
        const auto dispatch = [&vigil, &value](uint32_t place) {
            const OpData d = make_op_after_equal_ones(3, place, value++);
            (void)crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        };
        for (uint32_t op = 0; op < equal_ops; ++op)
            dispatch(0);
        for (uint32_t place = kEqualOps; place < K; ++place) {
            CRUCIBLE_FATAL_INVARIANT(!vigil.context().is_compiled());
            dispatch(place);
        }
        CRUCIBLE_FATAL_INVARIANT(vigil.context().is_compiled());
        for (uint32_t op = 0; op < K; ++op)
            CRUCIBLE_FATAL_INVARIANT(bound_value_of(vigil, OpIndex{op}) == value - int64_t{K} + int64_t{op});
    }
    ::fixy::check::pass(kTest, "  test_an_alignment_with_equal_first_ops_keeps_the_last_ones: PASSED\n");
}

namespace {

// The op of the loop, or another last op, which gives the loop a second branch.
[[nodiscard]] OpData make_branch_op(Iteration iter, OpIndex op, bool is_second) {
    OpData d = make_scalar_op(iter, op, scalars_of(iter));
    if (is_second && op.raw() == NUM_OPS - 1) d.entry.schema_hash = SchemaHash{0x1F0};
    return d;
}

[[nodiscard]] DispatchResult dispatch_branch_op(Vigil& vigil, Iteration iter, OpIndex op, bool is_second) {
    const OpData d = make_branch_op(iter, op, is_second);
    return crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
}

}  // namespace

// The last op of an iteration switches the replay to the region of the other branch.  The ops
// before it ran in this iteration with a new step size.  So after the switch, the slots of the
// other region hold the values of these ops, and not the ones of its recording.
void test_a_switch_of_region_keeps_the_scalars_of_the_iteration() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    uint32_t next = 0;
    // Each branch runs until the Vigil replays it.
    for (const bool is_second : ::fixy::FixedArray<bool, 2>{false, true}) {
        bool replays_branch = false;
        for (uint32_t tries = 0; !replays_branch; ++tries) {
            CRUCIBLE_FATAL_INVARIANT(tries < 100);
            const Iteration iter{next++};
            uint32_t compiled = 0;
            for (uint32_t i = 0; i < NUM_OPS; i++)
                compiled += dispatch_branch_op(vigil, iter, OpIndex{i}, is_second).is_compiled() ? 1U : 0U;
            replays_branch = compiled == NUM_OPS;
            CRUCIBLE_FATAL_INVARIANT(vigil.flush(kTest).is_ok());
        }
    }
    const uint64_t diverged_before = vigil.diverged_count();
    const Iteration switched{next};
    for (uint32_t i = 0; i < NUM_OPS; i++)
        CRUCIBLE_FATAL_INVARIANT(dispatch_branch_op(vigil, switched, OpIndex{i}, false).is_compiled());
    CRUCIBLE_FATAL_INVARIANT(vigil.diverged_count() > diverged_before && "the last op switched the region");
    CRUCIBLE_FATAL_INVARIANT(bound_value_of(vigil, OpIndex{kStepOp}) == step_bits(switched));
    CRUCIBLE_FATAL_INVARIANT(bound_value_of(vigil, OpIndex{kScaleOp})
                             == ::fixy::bit_cast<int64_t>(2.0 * scalars_of(switched).step_size));
    ::fixy::check::pass(kTest, "  test_a_switch_of_region_keeps_the_scalars_of_the_iteration: PASSED\n");
}

}  // namespace test_vigil_dispatch
