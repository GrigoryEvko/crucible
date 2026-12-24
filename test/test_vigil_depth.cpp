// The nesting depth of each op, from the dispatch to the op of the region.
//
// An adapter gives the depth of an op to dispatch_op.  The ring, the detect
// stage, the work of the build stage and the build carry it beside the scope
// hash and the callsite hash, and the build writes it into the TraceEntry of
// the op.  A stage that drops the depth gives the region an op of depth zero.
// The depths below go round several values, so a dropped or moved depth reads
// as a different depth.
//
// The record stack of the Vigil counts the open nests.  Each nest takes the
// count as its depth, and each nest that opens inside it gets the count plus
// one.

#include "vigil_rig.h"

#include <crucible/ValidatedOp.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include "vigil_harness.h"

#include <cstdint>

namespace test_vigil {

namespace {

using divrig::K;
using divrig::NUM_OPS;

// The depth of op op_idx of each iteration.  Each value is the depth that a
// post-order nest gives: op 0 runs inside op 1, op 2 runs inside op 3, op 3
// runs inside op 4, and op 6 runs inside op 7.
constexpr ::fixy::FixedArray<uint16_t, NUM_OPS> DEPTH{1, 0, 2, 1, 0, 0, 1, 0};

[[nodiscard]] crucible::OpDepth depth_of(uint32_t op_idx) noexcept {
    return crucible::OpDepth{*DEPTH.get(op_idx).expect("a test reads an element at or past the count of its array")};
}

void dispatch_with_depth(crucible::Vigil& vigil, uint32_t iter, uint32_t op_idx) {
    const divrig::OpData made = divrig::op_at(iter, op_idx);
    const crucible::DispatchResult result = crucible::test::dispatch_synthetic(
        vigil, made.entry, made.metas, made.n_metas, crucible::ScopeHash{}, crucible::CallsiteHash{}, depth_of(op_idx));
    CRUCIBLE_TEST_ASSERT(kTest, result.is_record());
}

}  // namespace

void test_region_keeps_the_depth_of_each_op() {
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    // Two whole iterations and the head of a third: the shortest input that
    // makes the detector publish a region.
    for (uint32_t iter = 0; iter < 2; ++iter) {
        for (uint32_t op = 0; op < NUM_OPS; ++op)
            dispatch_with_depth(vigil, iter, op);
    }
    for (uint32_t op = 0; op < K; ++op)
        dispatch_with_depth(vigil, 2, op);
    crucible::test::flush_and_wait_region_published(kTest, vigil);

    static_cast<void>(
        vigil
            .with_active_region(vigil.mint_producer_context(),
                                [](crucible::RegionNode const& region) noexcept {
                                    CRUCIBLE_TEST_ASSERT(kTest, region.num_ops() == NUM_OPS);
                                    for (uint32_t op = 0; op < NUM_OPS; ++op) {
                                        CRUCIBLE_TEST_ASSERT(kTest, region.op_at(op).schema_hash == divrig::SCHEMA[op]);
                                        CRUCIBLE_TEST_ASSERT(
                                            kTest, region.op_at(op).depth == depth_of(op)
                                                       && "the region holds the depth that the dispatch gave");
                                    }
                                })
            .expect("the flush published a region"));

    ::fixy::check::pass(kTest, "  test_region_keeps_the_depth_of_each_op: PASSED\n");
}

// A period of more ops than the first capacity of the ops that the detect
// stage holds (4096), so that the detect stage grows its arrays while it
// holds the period.  The growth copies the depth of each held op.
void test_region_keeps_the_depth_past_a_growth_of_the_held_ops() {
    constexpr uint32_t kLongPeriod = 5000;
    constexpr uint16_t kDepths = 5;
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    const auto dispatch = [&vigil](uint32_t op) {
        crucible::TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x10000 + op};
        entry.shape_hash = crucible::ShapeHash{0x20000 + op};
        auto const sealed = crucible::test::seal_entry(entry);
        const crucible::DispatchResult result =
            vigil.dispatch_op(crucible::test::certify_synthetic_op(sealed), crucible::ScopeHash{},
                              crucible::CallsiteHash{}, crucible::OpDepth{static_cast<uint16_t>(op % kDepths)});
        CRUCIBLE_TEST_ASSERT(kTest, result.is_record());
    };
    for (uint32_t iter = 0; iter < 2; ++iter) {
        for (uint32_t op = 0; op < kLongPeriod; ++op)
            dispatch(op);
    }
    for (uint32_t op = 0; op < K; ++op)
        dispatch(op);
    crucible::test::flush_and_wait_region_published(kTest, vigil);

    static_cast<void>(
        vigil
            .with_active_region(
                vigil.mint_producer_context(),
                [](crucible::RegionNode const& region) noexcept {
                    CRUCIBLE_TEST_ASSERT(kTest, region.num_ops() == kLongPeriod);
                    for (uint32_t op = 0; op < kLongPeriod; ++op) {
                        CRUCIBLE_TEST_ASSERT(kTest, region.op_at(op).schema_hash == crucible::SchemaHash{0x10000 + op});
                        CRUCIBLE_TEST_ASSERT(kTest, region.op_at(op).depth
                                                            == crucible::OpDepth{static_cast<uint16_t>(op % kDepths)}
                                                        && "the growth of the held ops keeps the depth of each op");
                    }
                })
            .expect("the flush published a region"));

    ::fixy::check::pass(kTest, "  test_region_keeps_the_depth_past_a_growth_of_the_held_ops: PASSED\n");
}

void test_op_nest_counts_the_open_records() {
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    crucible::OpRecordStack& stack = vigil.op_record_stack(vigil.mint_producer_context());
    CRUCIBLE_TEST_ASSERT(kTest, stack.depth().is_top());
    stack.with_nest([&stack](crucible::OpDepth outer) {
        CRUCIBLE_TEST_ASSERT(kTest, outer == crucible::OpDepth{0});
        CRUCIBLE_TEST_ASSERT(kTest, stack.depth() == crucible::OpDepth{1});
        stack.with_nest([&stack](crucible::OpDepth middle) {
            stack.with_nest([&stack, middle](crucible::OpDepth inner) {
                CRUCIBLE_TEST_ASSERT(kTest, middle == crucible::OpDepth{1});
                CRUCIBLE_TEST_ASSERT(kTest, inner == crucible::OpDepth{2});
                CRUCIBLE_TEST_ASSERT(kTest, stack.depth() == crucible::OpDepth{3});
            });
        });
        // A nest that opens after two nests closed takes the depth that they
        // took first.
        stack.with_nest(
            [](crucible::OpDepth sibling) { CRUCIBLE_TEST_ASSERT(kTest, sibling == crucible::OpDepth{1}); });
    });
    CRUCIBLE_TEST_ASSERT(kTest, stack.depth().is_top() && "each close gives back the depth of its open");

    // The count stops at the largest value of its word.
    const crucible::OpDepth deepest{UINT16_MAX};
    CRUCIBLE_TEST_ASSERT(kTest, deepest.nested() == deepest);
    CRUCIBLE_TEST_ASSERT(kTest, crucible::OpDepth{}.nested() == crucible::OpDepth{1});

    ::fixy::check::pass(kTest, "  test_op_nest_counts_the_open_records: PASSED\n");
}

namespace {

// Gives the Vigil one op with no tensor at the depth, as an adapter gives an
// op of a nest.
void give_op_at(crucible::Vigil& vigil, uint64_t schema, crucible::OpDepth depth) {
    crucible::TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{schema};
    entry.shape_hash = crucible::ShapeHash{schema + 0x1000};
    auto const sealed = crucible::test::seal_entry(entry);
    (void)vigil.dispatch_op(crucible::test::certify_synthetic_op(sealed), crucible::ScopeHash{},
                            crucible::CallsiteHash{}, depth);
}

}  // namespace

// A nest gives the opaque op at its own depth when its own op did not reach
// the Vigil, with or without ops inside it that did.  The record stack counts
// each op that reaches the Vigil, so the count and the last depth show each
// entry.
void test_unrecorded_op_gives_its_opaque_op() {
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    const crucible::VigilFgCtx fg = vigil.mint_producer_context();
    const crucible::OpRecordStack& stack = vigil.op_record_stack(fg);
    const crucible::OpDepth top{0};
    const crucible::OpDepth child{1};
    const crucible::OpDepth grandchild{2};

    // The op raises after a child reached the Vigil: one opaque op at the
    // depth of the op.
    uint64_t given = stack.given();
    vigil.with_op_nest([&](crucible::VigilOpNest const& nest) { give_op_at(*nest.vigil(), 0x300, child); });
    CRUCIBLE_TEST_ASSERT(kTest, stack.given() == given + 2 && stack.last_given_depth() == top
                                    && "a raise after a child gives the opaque op at the depth of the op");

    // The op raises, or the adapter refuses it, before an op inside it
    // reached the Vigil: one opaque op at the depth of the op.
    given = stack.given();
    vigil.with_op_nest([](crucible::VigilOpNest const&) {});
    CRUCIBLE_TEST_ASSERT(kTest, stack.given() == given + 1 && stack.last_given_depth() == top
                                    && "a refused op with no child gives the opaque op");

    // A child raises after its own child reached the Vigil, and the unwind
    // passes through the parent: one opaque op at each depth, the child first.
    given = stack.given();
    vigil.with_op_nest([&](crucible::VigilOpNest const& parent) {
        parent.vigil()->with_op_nest(
            [&](crucible::VigilOpNest const& inner) { give_op_at(*inner.vigil(), 0x301, grandchild); });
        CRUCIBLE_TEST_ASSERT(kTest, parent.record_stack().given() == given + 2
                                        && parent.record_stack().last_given_depth() == child
                                        && "the child gives its entry at its own depth");
    });
    CRUCIBLE_TEST_ASSERT(kTest, stack.given() == given + 3 && stack.last_given_depth() == top
                                    && "the parent gives its entry after the entry of the child");

    // The parent catches the raise of the child and reaches the Vigil: the
    // child gives its opaque op, and the parent gives none.
    given = stack.given();
    vigil.with_op_nest([&](crucible::VigilOpNest const& parent) {
        parent.vigil()->with_op_nest(
            [&](crucible::VigilOpNest const& inner) { give_op_at(*inner.vigil(), 0x302, grandchild); });
        give_op_at(*parent.vigil(), 0x303, top);
    });
    CRUCIBLE_TEST_ASSERT(kTest, stack.given() == given + 3 && stack.last_given_depth() == top
                                    && "a parent that reaches the Vigil gives no opaque op");

    // An op of a larger depth that reached the Vigil before the nest opened
    // does not count for the nest: the refused op gives one opaque op.
    give_op_at(vigil, 0x304, crucible::OpDepth{3});
    given = stack.given();
    vigil.with_op_nest([](crucible::VigilOpNest const&) {});
    CRUCIBLE_TEST_ASSERT(kTest, stack.given() == given + 1 && stack.last_given_depth() == top
                                    && "an op given before the open does not count for the nest");

    // An op that reaches the Vigil after its child gives no opaque op.
    given = stack.given();
    vigil.with_op_nest([&](crucible::VigilOpNest const& nest) {
        give_op_at(*nest.vigil(), 0x305, child);
        give_op_at(*nest.vigil(), 0x306, top);
    });
    CRUCIBLE_TEST_ASSERT(kTest, stack.given() == given + 2 && "a recorded op gives no opaque op");

    // A recorded op with no child gives no opaque op.
    given = stack.given();
    vigil.with_op_nest([&](crucible::VigilOpNest const& nest) { give_op_at(*nest.vigil(), 0x307, top); });
    CRUCIBLE_TEST_ASSERT(kTest, stack.given() == given + 1 && "a recorded leaf op gives no opaque op");

    ::fixy::check::pass(kTest, "  test_unrecorded_op_gives_its_opaque_op: PASSED\n");
}

// The dispatch of a nest gives its op to the Vigil of the nest, at the depth of
// the nest, and the nest then gives no opaque op.
void test_a_nest_dispatches_its_op_at_its_depth() {
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    const crucible::VigilFgCtx fg = vigil.mint_producer_context();
    const crucible::OpRecordStack& stack = vigil.op_record_stack(fg);
    const auto is_recorded_in = [](crucible::VigilOpNest const& nest, uint64_t schema) {
        crucible::TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{schema};
        entry.shape_hash = crucible::ShapeHash{schema + 0x1000};
        auto const sealed = crucible::test::seal_entry(entry);
        return crucible::Vigil::dispatch_nested_op(nest, crucible::test::certify_synthetic_op(sealed)).is_record();
    };

    const uint64_t given = stack.given();
    const uint64_t produced = vigil.ring_total_produced();
    vigil.with_op_nest([&](crucible::VigilOpNest const& parent) {
        parent.vigil()->with_op_nest(
            [&](crucible::VigilOpNest const& child) { CRUCIBLE_TEST_ASSERT(kTest, is_recorded_in(child, 0x500)); });
        CRUCIBLE_TEST_ASSERT(kTest, parent.record_stack().given() == given + 1
                                        && parent.record_stack().last_given_depth() == crucible::OpDepth{1});
        CRUCIBLE_TEST_ASSERT(kTest, is_recorded_in(parent, 0x501));
    });
    CRUCIBLE_TEST_ASSERT(kTest, stack.given() == given + 2 && stack.last_given_depth() == crucible::OpDepth{0});
    CRUCIBLE_TEST_ASSERT(kTest, vigil.ring_total_produced() == produced + 2);

    ::fixy::check::pass(kTest, "  test_a_nest_dispatches_its_op_at_its_depth: PASSED\n");
}

namespace {

// One iteration of a loop of NUM_OPS ops: op 3 runs op 2 inside it, and the
// other ops run at the top.  When does_raise is true, op 3 raises after op 2
// reached the Vigil, so its nest gives the opaque op in its place.
void give_iteration(crucible::Vigil& vigil, bool does_raise) {
    for (uint32_t op = 0; op < NUM_OPS; ++op) {
        if (op == 2) continue;
        if (op != 3) {
            give_op_at(vigil, 0x400 + op, crucible::OpDepth{0});
            continue;
        }
        vigil.with_op_nest([does_raise](crucible::VigilOpNest const& nest) {
            give_op_at(*nest.vigil(), 0x402, crucible::OpDepth{1});
            if (!does_raise) give_op_at(*nest.vigil(), 0x403, nest.depth());
        });
    }
}

// The count of the iterations of each loop.  The detector of a loop of the
// control publishes a region after two iterations and a head of the third.
constexpr uint32_t kIterations = 6;

}  // namespace

// A loop whose op raises after an op inside it reached the Vigil gives the
// opaque op in each iteration, and the build makes a region that holds it, as
// for the same loop with no raise.
void test_opaque_op_builds_a_region() {
    const auto build_region = [](bool does_raise) {
        crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
        for (uint32_t iter = 0; iter < kIterations; ++iter)
            give_iteration(vigil, does_raise);
        crucible::test::flush_and_wait_region_published(kTest, vigil);
    };
    build_region(true);
    build_region(false);

    ::fixy::check::pass(kTest, "  test_opaque_op_builds_a_region: PASSED\n");
}

namespace {

// The most iterations that a loop gives before it replays.
constexpr uint32_t kReplayBound = 16;

// The op after the nest of op 3.  The replay diverges at the close of that
// nest and records no entry for it, so op 4 is the first op that the loop
// records after the divergence.
constexpr uint32_t kFirstOpAfterTheClose = 4;

// How op 3 of an iteration of NestedLoop ends.
enum class NestEnd : uint8_t {
    // Op 3 reaches the Vigil after op 2, as in each iteration of the rig.
    RECORDED,
    // Op 3 raises after op 2 reached the Vigil, so its nest gives the opaque
    // op in its place.
    RAISED,
};

// A loop of the ops of the rig: op 3 runs op 2 inside it, and the other ops
// run at the top.  The ops of the rig have tensors, so a region of the loop
// has a memory plan and replays.
class NestedLoop {
public:
    // Gives one iteration.  after_close runs after the close of the nest of
    // op 3 and before op 4.
    template <class AfterClose>
    void give_iteration(NestEnd end, AfterClose&& after_close) {
        for (uint32_t op = 0; op < NUM_OPS; ++op) {
            if (op == 2) continue;
            if (op != 3) {
                give_op(vigil, divrig::op_at(iteration_, op), crucible::OpDepth{0});
                continue;
            }
            vigil.with_op_nest([iteration = iteration_, end](crucible::VigilOpNest const& nest) {
                give_op(*nest.vigil(), divrig::op_at(iteration, 2), crucible::OpDepth{1});
                if (end == NestEnd::RECORDED) give_op(*nest.vigil(), divrig::op_at(iteration, 3), nest.depth());
            });
            after_close();
        }
        ++iteration_;
    }

    void give_iteration(NestEnd end) {
        give_iteration(end, [] noexcept {});
    }

    // Gives iterations of the end until the loop replays, at most
    // kReplayBound of them.  A flush after each recorded iteration makes the
    // result independent of the speed of the background thread.
    void give_iterations_until_replay(NestEnd end = NestEnd::RECORDED) {
        for (uint32_t step = 0; step < kReplayBound && !vigil.is_compiled(); ++step) {
            give_iteration(end);
            if (!vigil.is_compiled()) CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
        }
    }

    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

private:
    static void give_op(crucible::Vigil& to, const divrig::OpData& made, crucible::OpDepth depth) {
        (void)crucible::test::dispatch_synthetic(to, made.entry, made.metas, made.n_metas, crucible::ScopeHash{},
                                                 crucible::CallsiteHash{}, depth);
    }

    uint32_t iteration_ = 0;
};

// Gives a replayed loop one iteration in which op 3 raises.  The region holds
// no opaque op, so the replay diverges at the opaque op of the nest, before
// op 4 arrives.  A replay that took the close with no compare would stay
// compiled until op 4.
void give_raise_to_a_replayed_loop(NestedLoop& loop) {
    loop.give_iterations_until_replay();
    CRUCIBLE_TEST_ASSERT(kTest, loop.vigil.is_compiled() && loop.vigil.diverged_count() == 0
                                    && "the loop replays before the raise");
    // The replay of the next iteration starts at op 0 of the region.
    loop.give_iteration(NestEnd::RECORDED);
    CRUCIBLE_TEST_ASSERT(kTest, loop.vigil.is_compiled() && loop.vigil.diverged_count() == 0);

    bool is_close_checked = false;
    loop.give_iteration(NestEnd::RAISED, [&loop, &is_close_checked] {
        CRUCIBLE_TEST_ASSERT(kTest, !loop.vigil.is_compiled() && loop.vigil.diverged_count() == 1
                                        && "the replay diverges at the close of the nest");
        is_close_checked = true;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_close_checked);
}

}  // namespace

// The raise of one iteration does not change the loop.  So after the
// divergence at the close, the loop replays again with a region of the ops of
// one iteration.  The region starts at the first op that the loop recorded
// after the close, and it holds no opaque op.
void test_replay_diverges_at_the_close_of_a_nest() {
    NestedLoop loop;
    give_raise_to_a_replayed_loop(loop);

    loop.give_iterations_until_replay();
    CRUCIBLE_TEST_ASSERT(kTest, loop.vigil.is_compiled() && "the loop replays again after the divergence");
    static_cast<void>(
        loop.vigil
            .with_active_region(
                loop.vigil.mint_producer_context(),
                [](crucible::RegionNode const& region) noexcept {
                    CRUCIBLE_TEST_ASSERT(kTest, region.num_ops() == NUM_OPS && !region.has_opaque_op()
                                                    && "the region holds the ops of one iteration");
                    for (uint32_t op = 0; op < NUM_OPS; ++op) {
                        CRUCIBLE_TEST_ASSERT(
                            kTest,
                            region.op_at(op).schema_hash == divrig::SCHEMA[(kFirstOpAfterTheClose + op) % NUM_OPS]
                                && "the region starts at the first op that the loop recorded after the close");
                    }
                })
            .expect("a region replays"));

    constexpr uint32_t kReplayed = 3;
    loop.give_iteration(NestEnd::RECORDED);
    const uint64_t replayed = loop.vigil.compiled_iterations();
    for (uint32_t step = 0; step < kReplayed; ++step)
        loop.give_iteration(NestEnd::RECORDED);
    CRUCIBLE_TEST_ASSERT(kTest,
                         loop.vigil.diverged_count() == 1 && loop.vigil.compiled_iterations() == replayed + kReplayed);

    ::fixy::check::pass(kTest, "  test_replay_diverges_at_the_close_of_a_nest: PASSED\n");
}

// A loop whose op 3 raises in each iteration after the divergence gives the
// opaque op in each iteration.  The build makes a region that holds it, and
// the replay matches it as each op, so the loop replays again and diverges no
// more.
void test_raise_in_each_iteration_after_a_replay_replays_the_opaque_op() {
    NestedLoop loop;
    give_raise_to_a_replayed_loop(loop);

    loop.give_iterations_until_replay(NestEnd::RAISED);
    CRUCIBLE_TEST_ASSERT(kTest, loop.vigil.is_compiled() && "a loop that raises in each iteration replays");
    static_cast<void>(loop.vigil
                          .with_active_region(loop.vigil.mint_producer_context(),
                                              [](crucible::RegionNode const& region) noexcept {
                                                  CRUCIBLE_TEST_ASSERT(kTest, region.has_opaque_op()
                                                                                  && "the region holds the opaque op");
                                              })
                          .expect("a region replays"));

    constexpr uint32_t kReplayed = 3;
    loop.give_iteration(NestEnd::RAISED);
    const uint64_t replayed = loop.vigil.compiled_iterations();
    for (uint32_t step = 0; step < kReplayed; ++step)
        loop.give_iteration(NestEnd::RAISED);
    CRUCIBLE_TEST_ASSERT(kTest, loop.vigil.diverged_count() == 1
                                    && loop.vigil.compiled_iterations() == replayed + kReplayed
                                    && "the replay matches the opaque op in each iteration");

    ::fixy::check::pass(kTest, "  test_raise_in_each_iteration_after_a_replay_replays_the_opaque_op: PASSED\n");
}

}  // namespace test_vigil
