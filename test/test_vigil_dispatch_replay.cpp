// Replay, divergence and recovery of test_vigil_dispatch, driven through
// dispatch_op.

#include "vigil_dispatch.h"

#include <crucible/Vigil.h>
#include "vigil_harness.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <cstdint>
#include <cstdio>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using namespace crucible;

namespace test_vigil_dispatch {

using crucible::test::flush_and_wait_region_published;

void test_dispatch_basic() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    feed_record(vigil, 0);
    feed_record(vigil, 1);
    feed_trigger(vigil, 2);

    flush_and_wait_region_published(kTest, vigil);

    align_and_activate(vigil, 3);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.compiled_iterations() == 1);

    uint32_t match_count = 0;
    uint32_t complete_count = 0;
    for (uint32_t i = 0; i < NUM_OPS; i++) {
        auto d = make_op(4, i);
        auto result = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, result.is_compiled());
        // Each compiled result names its op, and the COMPLETE of the last op
        // names the last op, although the reset put the cursor on the first.
        CRUCIBLE_FATAL_INVARIANT(crucible::test::compiled_op_index_of(result) == OpIndex{i});

        if (result.status() == ReplayStatus::MATCH)
            match_count++;
        else if (result.status() == ReplayStatus::COMPLETE)
            complete_count++;
    }

    CRUCIBLE_TEST_ASSERT(kTest, match_count == NUM_OPS - 1);
    CRUCIBLE_TEST_ASSERT(kTest, complete_count == 1);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.compiled_iterations() == 2);

    // The recorded op of a divergence carries no op index.
    TraceRing::Entry bad{};
    bad.schema_hash = SchemaHash{0xBAD};
    bad.shape_hash = SHAPE[0];
    bad.num_inputs = 0;
    bad.num_outputs = 1;
    const ::fixy::FixedArray<TensorMeta, 1> bad_meta{make_meta(fake_ptr(5, 0))};
    const DispatchResult recorded = crucible::test::dispatch_synthetic(vigil, bad, bad_meta, 1);
    CRUCIBLE_FATAL_INVARIANT(recorded.is_record() && recorded.compiled().is_none());

    ::fixy::check::pass(kTest, "  test_dispatch_basic: PASSED\n");
}

void test_dispatch_divergence() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    feed_record(vigil, 0);
    feed_record(vigil, 1);
    feed_trigger(vigil, 2);

    flush_and_wait_region_published(kTest, vigil);
    align_and_activate(vigil, 3);

    for (uint32_t i = 0; i < 3; i++) {
        auto d = make_op(4, i);
        auto result = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, result.is_compiled());
        CRUCIBLE_TEST_ASSERT(kTest, result.status() == ReplayStatus::MATCH);
    }

    // The shape still matches at this position, so only the schema can
    // be what trips the guard.
    TraceRing::Entry bad_entry{};
    bad_entry.schema_hash = SchemaHash{0xBAD};
    bad_entry.shape_hash = SHAPE[3];
    bad_entry.num_inputs = 1;
    bad_entry.num_outputs = 1;
    ::fixy::FixedArray<TensorMeta, 2> bad_metas{};
    bad_metas.set(::fixy::index<0>(), make_meta(fake_ptr(4, 2)));
    bad_metas.set(::fixy::index<1>(), make_meta(fake_ptr(4, 3)));

    auto result = crucible::test::dispatch_synthetic(vigil, bad_entry, bad_metas, 2);
    CRUCIBLE_TEST_ASSERT(kTest, result.is_record());
    CRUCIBLE_TEST_ASSERT(kTest, result.status() == ReplayStatus::DIVERGED);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.diverged_count() == 1);

    auto d = make_op(4, 4);
    auto result2 = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
    CRUCIBLE_TEST_ASSERT(kTest, result2.is_record());
    CRUCIBLE_TEST_ASSERT(kTest, !vigil.context().is_compiled());

    ::fixy::check::pass(kTest, "  test_dispatch_divergence: PASSED\n");
}

void test_dispatch_recovery() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    feed_record(vigil, 0);
    feed_record(vigil, 1);
    feed_trigger(vigil, 2);

    flush_and_wait_region_published(kTest, vigil);

    align_and_activate(vigil, 3);

    TraceRing::Entry bad{};
    bad.schema_hash = SchemaHash{0xBAD};
    bad.shape_hash = SHAPE[0];
    bad.num_inputs = 0;
    bad.num_outputs = 1;
    const ::fixy::FixedArray<TensorMeta, 1> bad_meta{make_meta(fake_ptr(99, 0))};

    auto r_div = crucible::test::dispatch_synthetic(vigil, bad, bad_meta, 1);
    CRUCIBLE_TEST_ASSERT(kTest, r_div.is_record());
    CRUCIBLE_TEST_ASSERT(kTest, r_div.status() == ReplayStatus::DIVERGED);
    CRUCIBLE_TEST_ASSERT(kTest, !vigil.context().is_compiled());

    // The ring still holds the alignment and divergence noise, so a
    // couple of clean iterations would not be enough to give the
    // background thread two clean boundaries to work from.  Six is.
    for (uint32_t iter = 10; iter < 16; iter++)
        feed_record(vigil, iter);
    feed_trigger(vigil, 16);

    // Divergence put the mode back to recording, so this call is waiting
    // for a fresh transition rather than observing the original one.
    flush_and_wait_region_published(kTest, vigil);

    align_and_activate(vigil, 17);

    for (uint32_t i = 0; i < NUM_OPS; i++) {
        auto d = make_op(18, i);
        auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, r.is_compiled());
    }

    ::fixy::check::pass(kTest, "  test_dispatch_recovery: PASSED\n");
}

namespace {

// Dispatches one op that no iteration holds, and checks that it diverges.
void diverge_at(Vigil& vigil, SchemaHash schema_hash) {
    TraceRing::Entry bad{};
    bad.schema_hash = schema_hash;
    bad.shape_hash = SHAPE[0];
    bad.num_inputs = 0;
    bad.num_outputs = 1;
    const ::fixy::FixedArray<TensorMeta, 1> bad_meta{make_meta(fake_ptr(99, 0))};
    const DispatchResult result = crucible::test::dispatch_synthetic(vigil, bad, bad_meta, 1);
    CRUCIBLE_TEST_ASSERT(kTest, result.status() == ReplayStatus::DIVERGED);
    CRUCIBLE_TEST_ASSERT(kTest, !vigil.context().is_compiled());
}

// The count of the ops of the region that the context of the Vigil replays.
[[nodiscard]] uint32_t replayed_op_count(Vigil const& vigil) noexcept {
    return vigil.context()
        .with_active_region([](RegionNode const& region) noexcept { return region.num_ops(); })
        .expect("the Vigil replays a region");
}

// Records six clean iterations from first_iter, waits for the region, and
// aligns to it.  Returns the count of the ops of the region.
[[nodiscard]] uint32_t record_and_align(Vigil& vigil, uint32_t first_iter) {
    for (uint32_t iter = first_iter; iter < first_iter + 6; iter++)
        feed_record(vigil, iter);
    feed_trigger(vigil, first_iter + 6);
    flush_and_wait_region_published(kTest, vigil);
    align_and_activate(vigil, first_iter + 7);
    return replayed_op_count(vigil);
}

}  // namespace

// Two one-time events at two ops.  The first refutes the true period, and
// the Vigil compiles again with the fallback of two iterations.  The second
// makes the fallback diverge at another op, which lifts the refutation of
// the true period, so the Vigil compiles again with one iteration.
void test_dispatch_recovery_after_a_divergence_at_another_op() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    feed_record(vigil, 0);
    feed_record(vigil, 1);
    feed_trigger(vigil, 2);
    flush_and_wait_region_published(kTest, vigil);
    align_and_activate(vigil, 3);
    CRUCIBLE_TEST_ASSERT(kTest, replayed_op_count(vigil) == NUM_OPS);

    diverge_at(vigil, SchemaHash{0xBAD});
    CRUCIBLE_TEST_ASSERT(kTest, record_and_align(vigil, 10) == 2 * NUM_OPS);

    // align_and_activate leaves the engine at the second iteration of the
    // fallback, so the next op diverges from that region.
    diverge_at(vigil, SchemaHash{0xBAD2});
    CRUCIBLE_TEST_ASSERT(kTest, record_and_align(vigil, 20) == NUM_OPS);
    for (uint32_t i = 0; i < NUM_OPS; i++) {
        auto d = make_op(28, i);
        const DispatchResult result = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, result.is_compiled());
    }
    CRUCIBLE_TEST_ASSERT(kTest, vigil.diverged_count() == 2);

    ::fixy::check::pass(kTest, "  test_dispatch_recovery_after_a_divergence_at_another_op: PASSED\n");
}

namespace {

// The schema of the last op of an iteration of the variant B, in place of
// SCHEMA[NUM_OPS - 1] of the variant A.
constexpr SchemaHash kVariantSchema{0xB0B};

// The op at op_idx of an iteration of the variant A, as make_op gives it, or
// of the variant B, whose last op has kVariantSchema.
[[nodiscard]] OpData make_variant_op(uint32_t iter, uint32_t op_idx, bool is_variant_b) {
    OpData d = make_op(iter, op_idx);
    if (is_variant_b && op_idx == NUM_OPS - 1) d.entry.schema_hash = kVariantSchema;
    return d;
}

// The result of the dispatch of one op through dispatch_op.
[[nodiscard]] DispatchResult dispatch_data(Vigil& vigil, OpData const& d) {
    return crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
}

// Records six clean iterations of the variant B from first_iter, waits for
// the region, and aligns to it, as record_and_align does for the variant A.
void record_and_align_variant_b(Vigil& vigil, uint32_t first_iter) {
    for (uint32_t iter = first_iter; iter < first_iter + 6; iter++) {
        for (uint32_t i = 0; i < NUM_OPS; i++) {
            auto d = make_variant_op(iter, i, true);
            (void)crucible::test::record_synthetic(vigil, d.entry, d.metas, d.n_metas);
        }
    }
    feed_trigger(vigil, first_iter + 6);
    flush_and_wait_region_published(kTest, vigil);
    for (uint32_t i = 0; i < NUM_OPS; i++) {
        const DispatchResult result = dispatch_data(vigil, make_variant_op(first_iter + 7, i, true));
        CRUCIBLE_TEST_ASSERT(kTest, i < K ? result.is_record() : result.is_compiled());
    }
}

// The content hash of the region that the context of the Vigil replays.
[[nodiscard]] ContentHash replayed_content_hash(Vigil const& vigil) noexcept {
    return vigil.context()
        .with_active_region([](RegionNode const& region) noexcept { return region.content_hash; })
        .expect("the Vigil replays a region");
}

// The content hash of the active region that the Vigil gives its readers,
// such as the prepare of a region replay and the status of the vessel.
[[nodiscard]] ContentHash active_content_hash(Vigil& vigil) noexcept {
    return vigil
        .with_active_region(vigil.mint_producer_context(),
                            [](RegionNode const& region) noexcept { return region.content_hash; })
        .expect("the Vigil holds an active region");
}

}  // namespace

// A loop that runs the variant A, then the variant B, then A again.  The
// divergence back to A switches the context to the region of A in the region
// cache.  The active region that the Vigil gives its readers is then the
// region of A, the region that the context replays.
void test_switch_to_a_cached_region_makes_it_active() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    feed_record(vigil, 0);
    feed_record(vigil, 1);
    feed_trigger(vigil, 2);
    flush_and_wait_region_published(kTest, vigil);
    align_and_activate(vigil, 3);
    const ContentHash region_a = replayed_content_hash(vigil);
    CRUCIBLE_TEST_ASSERT(kTest, active_content_hash(vigil) == region_a);

    // The last op of B diverges from A, and the cache holds no region of B,
    // so the Vigil records B and compiles its region.
    for (uint32_t i = 0; i + 1 < NUM_OPS; i++)
        CRUCIBLE_TEST_ASSERT(kTest, dispatch_data(vigil, make_variant_op(4, i, true)).is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, dispatch_data(vigil, make_variant_op(4, NUM_OPS - 1, true)).status()
                                    == ReplayStatus::DIVERGED);
    record_and_align_variant_b(vigil, 10);
    const ContentHash region_b = replayed_content_hash(vigil);
    CRUCIBLE_TEST_ASSERT(kTest, region_b != region_a);
    CRUCIBLE_TEST_ASSERT(kTest, active_content_hash(vigil) == region_b);

    // The last op of A diverges from B at the same position, and the region
    // of A in the cache matches each op before it, so the context switches.
    for (uint32_t i = 0; i < NUM_OPS; i++)
        CRUCIBLE_TEST_ASSERT(kTest, dispatch_data(vigil, make_variant_op(20, i, false)).is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, replayed_content_hash(vigil) == region_a);
    CRUCIBLE_TEST_ASSERT(kTest, active_content_hash(vigil) == region_a);

    ::fixy::check::pass(kTest, "  test_switch_to_a_cached_region_makes_it_active: PASSED\n");
}

}  // namespace test_vigil_dispatch
