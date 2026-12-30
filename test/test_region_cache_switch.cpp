// A switch between two cached variants of test_region_cache, a lookup that
// misses, and a region whose pool the host refuses.

#include "region_cache.h"

#include <crucible/Vigil.h>
#include "foundation/limited_child.h"
#include "vigil_harness.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <cstdint>
#include <cstdio>

using namespace crucible;

namespace test_region_cache {

using crucible::test::flush_and_wait_region_published;

// Once both variants are cached, a switch between them at the first
// diverging op must come out of the cache.
void test_cache_switch_mid_iter() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    feed_record(vigil, SHAPE_A, 0, 0);
    feed_record(vigil, SHAPE_A, 0, 1);
    feed_trigger(vigil, SHAPE_A, 0, 2);

    flush_and_wait_region_published(kTest, vigil);
    align_and_activate(vigil, SHAPE_A, 0, 3);

    CRUCIBLE_TEST_ASSERT(kTest, vigil.region_cache().size() == 1);

    for (uint32_t i = 0; i < NUM_OPS; i++) {
        auto d = make_op(SHAPE_A, 0, 4, i);
        auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, r.is_compiled());
    }

    for (uint32_t i = 0; i < 3; i++) {
        auto d = make_op(SHAPE_A, 0, 5, i);
        auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, r.is_compiled());
    }
    auto dB3 = make_op(SHAPE_B, 1, 5, 3);
    auto r_div = crucible::test::dispatch_synthetic(vigil, dB3.entry, dB3.metas, dB3.n_metas);
    CRUCIBLE_TEST_ASSERT(kTest, r_div.is_record());
    CRUCIBLE_TEST_ASSERT(kTest, r_div.status() == ReplayStatus::DIVERGED);

    for (uint32_t iter = 10; iter < 16; iter++)
        feed_record(vigil, SHAPE_B, 1, iter);
    feed_trigger(vigil, SHAPE_B, 1, 16);

    flush_and_wait_region_published(kTest, vigil);
    align_and_activate(vigil, SHAPE_B, 1, 17);

    CRUCIBLE_TEST_ASSERT(kTest, vigil.region_cache().size() == 2);

    for (uint32_t i = 0; i < NUM_OPS; i++) {
        auto d = make_op(SHAPE_B, 1, 18, i);
        auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, r.is_compiled());
    }

    // Ops 0 to 2 are the shared prefix, so the switch back to A can only
    // show up at op 3.
    for (uint32_t i = 0; i < 3; i++) {
        auto d = make_op(SHAPE_A, 0, 19, i);
        auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, r.is_compiled());
    }

    auto dA3 = make_op(SHAPE_A, 0, 19, 3);
    auto r_switch = crucible::test::dispatch_synthetic(vigil, dA3.entry, dA3.metas, dA3.n_metas);

    CRUCIBLE_TEST_ASSERT(kTest, r_switch.is_compiled() && "Expected instant cache switch to variant A");

    for (uint32_t i = 4; i < NUM_OPS; i++) {
        auto d = make_op(SHAPE_A, 0, 19, i);
        auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, r.is_compiled());
    }

    ::fixy::check::pass(kTest, "  test_cache_switch_mid_iter: PASSED\n");
}

void test_cache_miss_fallback() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    feed_record(vigil, SHAPE_A, 0, 0);
    feed_record(vigil, SHAPE_A, 0, 1);
    feed_trigger(vigil, SHAPE_A, 0, 2);

    flush_and_wait_region_published(kTest, vigil);
    align_and_activate(vigil, SHAPE_A, 0, 3);

    // A schema no cached region carries, so the lookup must miss.
    TraceRing::Entry bad{};
    bad.schema_hash = SchemaHash{0xDEAD};
    bad.shape_hash = ShapeHash{0xBEEF};
    bad.num_inputs = 0;
    bad.num_outputs = 1;
    const ::fixy::FixedArray<TensorMeta, 1> bad_meta{make_meta(fake_ptr(99, 99, 0), 512)};

    auto r = crucible::test::dispatch_synthetic(vigil, bad, bad_meta, 1);
    CRUCIBLE_TEST_ASSERT(kTest, r.is_record());
    CRUCIBLE_TEST_ASSERT(kTest, r.status() == ReplayStatus::DIVERGED);
    CRUCIBLE_TEST_ASSERT(kTest, !vigil.context().is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, vigil.diverged_count() == 1);

    CRUCIBLE_TEST_ASSERT(kTest, vigil.region_cache().size() == 1);

    ::fixy::check::pass(kTest, "  test_cache_miss_fallback: PASSED\n");
}

namespace {

// The streams of the tests of a refusal: variant A, the wide variant, and the
// variant with no plan.
enum class Stream : uint8_t {
    A,
    Wide,
    NoPlan,
};

// One op of a stream: the iteration and the position of the op in it.  A
// caller names each field, so no call swaps the two numbers.
struct StreamOp {
    Stream stream = Stream::A;
    uint32_t iter = 0;
    uint32_t op = 0;
};

// Gives the Vigil one op of a stream through dispatch_op, and gives the
// result.
[[nodiscard]] DispatchResult dispatch_one(Vigil& vigil, StreamOp at) {
    const uint32_t wide = (at.stream == Stream::Wide) ? kWideVariant : kNoPlanVariant;
    auto given =
        (at.stream == Stream::A) ? make_op(SHAPE_A, 0, at.iter, at.op) : make_op(SHAPE_B, wide, at.iter, at.op);
    return crucible::test::dispatch_synthetic(vigil, given.entry, given.metas, given.n_metas);
}

// Records a wide form of B until the pipeline publishes its region.
void publish_region_of(Vigil& vigil, uint32_t variant) {
    feed_record(vigil, SHAPE_B, variant, 0);
    feed_record(vigil, SHAPE_B, variant, 1);
    feed_trigger(vigil, SHAPE_B, variant, 2);
    flush_and_wait_region_published(kTest, vigil);
}

// The refusal of a read of the address of the first output, or no value for an address.
[[nodiscard]] ::fixy::Option<crucible::AddressRefusal> refusal_of_an_address(Vigil& vigil) {
    return vigil.resolve_slot_address(vigil.mint_producer_context(), crucible::OutputPosition{0}).err();
}

// True when the Vigil records and its mode cell holds the recording mode.
[[nodiscard]] bool records(Vigil const& vigil) { return vigil.context().is_recording() && !vigil.is_compiled(); }

}  // namespace

// The pipeline publishes the variant with no plan.  The activation at the last op
// of the alignment refuses it, and the Vigil records: the process goes on.  The
// region goes to no cache.  The lease of the alignment ends at the refusal, so the
// next ops of the stream record.  The host refuses no storage on this way.  The
// Vigil runs in a child under an address-space limit (foundation/limited_child.h).
void test_refused_region_at_an_alignment_records(::fixy::TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report =
        crucible::test::run_under_limit(test, ::fixy::ByteCount{kVigilRoomBytes}, [] noexcept {
            Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
            publish_region_of(vigil, kNoPlanVariant);

            for (uint32_t i = 0; i < K; i++) {
                const DispatchResult aligned = dispatch_one(vigil, {.stream = Stream::NoPlan, .iter = 3, .op = i});
                CRUCIBLE_TEST_ASSERT(kTest, aligned.is_record() && !aligned.enters_region());
            }
            CRUCIBLE_TEST_ASSERT(kTest, records(vigil) && vigil.region_cache().size() == 0);

            // The rest of the iteration and the first K ops of the next one
            // record.  The background can publish a region of these ops only
            // after the last of them, so no op of the loop aligns to a new region.
            for (uint32_t i = K; i < NUM_OPS + K; i++) {
                const DispatchResult recorded =
                    dispatch_one(vigil, {.stream = Stream::NoPlan, .iter = 3 + i / NUM_OPS, .op = i % NUM_OPS});
                CRUCIBLE_TEST_ASSERT(kTest, recorded.is_record() && records(vigil));
            }
            CRUCIBLE_TEST_ASSERT(kTest, vigil.region_cache().size() == 0 && vigil.context().storage_refusals() == 0);
        });
    crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "  test_refused_region_at_an_alignment_records: PASSED\n");
}

// The host cannot give the pool of the wide variant, and its region replays: no op
// asks for the block.  A read of an address asks for it, gives NoStorage, and the
// next ops replay.  Each read asks the host again, and no read counts as a refused
// activation.  The Vigil runs in a child under an address-space limit.
void test_region_with_no_room_for_its_pool_replays(::fixy::TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report =
        crucible::test::run_under_limit(test, ::fixy::ByteCount{kVigilRoomBytes}, [] noexcept {
            Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
            publish_region_of(vigil, kWideVariant);
            align_and_activate(vigil, SHAPE_B, kWideVariant, 3);
            for (uint32_t i = 0; i < 2 * NUM_OPS; i++) {
                const DispatchResult replayed =
                    dispatch_one(vigil, {.stream = Stream::Wide, .iter = 4 + i / NUM_OPS, .op = i % NUM_OPS});
                CRUCIBLE_TEST_ASSERT(kTest, replayed.is_compiled());
                CRUCIBLE_TEST_ASSERT(kTest,
                                     refusal_of_an_address(vigil) == ::fixy::some(crucible::AddressRefusal::NoStorage));
                CRUCIBLE_TEST_ASSERT(kTest, vigil.is_compiled() && !vigil.context().pool().is_backed());
            }
            CRUCIBLE_TEST_ASSERT(kTest, vigil.compiled_iterations() == 3 && vigil.diverged_count() == 0);
            CRUCIBLE_TEST_ASSERT(kTest, vigil.context().storage_refusals() == 0);
        });
    crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "  test_region_with_no_room_for_its_pool_replays: PASSED\n");
}

// The wide variant waits in the cache while the Vigil replays A with a backed
// pool.  The stream then diverges to the wide variant at op 3, the cache gives its
// region, and the switch asks for the pool, which the host refuses.  The context records
// after it, and the mode cell must hold the recording mode too: the switch
// stopped the replay itself, so no deactivation publishes the mode after it.
// The Vigil runs in a child under an address-space limit.
void test_refused_pool_at_a_switch_records(::fixy::TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report =
        crucible::test::run_under_limit(test, ::fixy::ByteCount{kVigilRoomBytes}, [] noexcept {
            Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
            publish_region_of(vigil, kWideVariant);

            // The stream of A does not hold the wide region: op 3 differs.  So
            // the alignment ends at its bound with no activation, and the
            // region goes to the cache.
            const uint32_t bound = Vigil::alignment_bound(NUM_OPS);
            for (uint32_t i = 0; i < bound; i++) {
                const DispatchResult walked =
                    dispatch_one(vigil, {.stream = Stream::A, .iter = 3 + i / NUM_OPS, .op = i % NUM_OPS});
                CRUCIBLE_TEST_ASSERT(kTest, walked.is_record());
            }
            CRUCIBLE_TEST_ASSERT(kTest, records(vigil) && vigil.context().storage_refusals() == 0);
            CRUCIBLE_TEST_ASSERT(kTest, vigil.region_cache().size() == 1);

            for (uint32_t iter = 10; iter < 16; iter++)
                feed_record(vigil, SHAPE_A, 0, iter);
            feed_trigger(vigil, SHAPE_A, 0, 16);
            flush_and_wait_region_published(kTest, vigil);
            align_and_activate(vigil, SHAPE_A, 0, 17);
            CRUCIBLE_TEST_ASSERT(kTest, vigil.is_compiled() && vigil.region_cache().size() == 2);

            // Ops 0 to 2 are the shared prefix, and op 3 of the wide variant
            // diverges.  The cache holds the wide region for that op.
            for (uint32_t i = 0; i < 3; i++) {
                const DispatchResult replayed = dispatch_one(vigil, {.stream = Stream::A, .iter = 18, .op = i});
                CRUCIBLE_TEST_ASSERT(kTest, replayed.is_compiled());
            }
            // A read of an address backs the pool of A, so the switch needs a block.
            CRUCIBLE_TEST_ASSERT(kTest, refusal_of_an_address(vigil).is_none());
            const DispatchResult diverged = dispatch_one(vigil, {.stream = Stream::Wide, .iter = 18, .op = 3});
            CRUCIBLE_TEST_ASSERT(kTest, diverged.is_record() && diverged.status() == ReplayStatus::DIVERGED);
            CRUCIBLE_TEST_ASSERT(kTest, vigil.context().is_recording() && vigil.context().storage_refusals() == 1);
            CRUCIBLE_TEST_ASSERT(kTest,
                                 !vigil.is_compiled() && "the mode cell must follow the context after a refusal");
            CRUCIBLE_TEST_ASSERT(kTest, vigil.diverged_count() == 1 && vigil.region_cache().size() == 2);

            // The next ops record, and none of them asks for a pool.
            for (uint32_t i = 4; i < NUM_OPS; i++) {
                const DispatchResult recorded = dispatch_one(vigil, {.stream = Stream::Wide, .iter = 18, .op = i});
                CRUCIBLE_TEST_ASSERT(kTest, recorded.is_record());
            }
            CRUCIBLE_TEST_ASSERT(kTest, records(vigil) && vigil.context().storage_refusals() == 1);
        });
    crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "  test_refused_pool_at_a_switch_records: PASSED\n");
}

}  // namespace test_region_cache
