// The pool behind the compiled iterations of test_vigil_dispatch: the data
// flow between the slots, and the bounds of each slot.

#include "vigil_dispatch.h"

#include <crucible/Vigil.h>
#include "vigil_harness.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include "tensor_data.h"
#include <cstdint>
#include <cstdio>
#include <cstring>

using namespace crucible;

namespace test_vigil_dispatch {

using crucible::test::flush_and_wait_region_published;

// Each op writes a distinct byte to its output and the next op reads it
// back from its input.  The pattern differs per op so that a stale or
// aliased slot shows up as the wrong byte rather than as a pass.
void test_dispatch_data_flow() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    feed_record(vigil, 0);
    feed_record(vigil, 1);
    feed_trigger(vigil, 2);

    flush_and_wait_region_published(kTest, vigil);
    align_and_activate(vigil, 3);

    auto d0 = make_op(4, 0);
    auto r0 = crucible::test::dispatch_synthetic(vigil, d0.entry, d0.metas, d0.n_metas);
    CRUCIBLE_TEST_ASSERT(kTest, r0.is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, r0.status() == ReplayStatus::MATCH);
    std::memset(
        crucible::test::host_ptr(vigil.resolve_slot_address(vigil.mint_producer_context(), crucible::OutputPosition{0})
                                     .expect("the replayed op has an output")),
        0x42, 4096);

    for (uint32_t i = 1; i < NUM_OPS - 1; i++) {
        auto d = make_op(4, i);
        auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, r.is_compiled());
        CRUCIBLE_TEST_ASSERT(kTest, r.status() == ReplayStatus::MATCH);

        auto* in_data = crucible::test::host_ptr<uint8_t>(
            vigil.resolve_slot_address(vigil.mint_producer_context(), crucible::InputPosition{0})
                .expect("the replayed op has an input"));
        uint8_t expected = static_cast<uint8_t>(0x42 + i - 1);
        for (uint32_t b = 0; b < 4096; b++)
            CRUCIBLE_TEST_ASSERT(kTest, in_data[b] == expected);

        std::memset(crucible::test::host_ptr(
                        vigil.resolve_slot_address(vigil.mint_producer_context(), crucible::OutputPosition{0})
                            .expect("the replayed op has an output")),
                    static_cast<int>(0x42 + i), 4096);
    }

    auto d7 = make_op(4, NUM_OPS - 1);
    auto r7 = crucible::test::dispatch_synthetic(vigil, d7.entry, d7.metas, d7.n_metas);
    CRUCIBLE_TEST_ASSERT(kTest, r7.is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, r7.status() == ReplayStatus::COMPLETE);

    auto* in_last = crucible::test::host_ptr<uint8_t>(
        vigil.resolve_slot_address(vigil.mint_producer_context(), crucible::InputPosition{0})
            .expect("the replayed op has an input"));
    uint8_t expected_last = static_cast<uint8_t>(0x42 + NUM_OPS - 2);
    for (uint32_t b = 0; b < 4096; b++)
        CRUCIBLE_TEST_ASSERT(kTest, in_last[b] == expected_last);

    // One iteration from the alignment helper, one from the loop above.
    CRUCIBLE_TEST_ASSERT(kTest, vigil.compiled_iterations() == 2);

    ::fixy::check::pass(kTest, "  test_dispatch_data_flow: PASSED\n");
}

void test_dispatch_pool_bounds() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    feed_record(vigil, 0);
    feed_record(vigil, 1);
    feed_trigger(vigil, 2);

    flush_and_wait_region_published(kTest, vigil);
    align_and_activate(vigil, 3);

    CRUCIBLE_TEST_ASSERT(kTest, vigil.context().pool().is_planned());
    CRUCIBLE_TEST_ASSERT(kTest, !vigil.context().pool().is_backed() && vigil.context().pool().block_bytes() == 0);

    for (uint32_t i = 0; i < NUM_OPS; i++) {
        auto d = make_op(4, i);
        auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, r.is_compiled());
        // A dispatch can switch the region and its pool, so the read takes the
        // pool after it.
        auto const& pool = vigil.context().pool();

        auto* p = crucible::test::host_ptr<uint8_t>(
            vigil.resolve_slot_address(vigil.mint_producer_context(), crucible::OutputPosition{0})
                .expect("the replayed op has an output"));
        // The output of the op starts at a byte of the pool, and its 4096
        // bytes end inside the pool.  offset_of compares the two addresses as
        // numbers, so an address outside the pool gives no position.
        auto const backed =
            pool.mint_backed_view(vigil.mint_producer_context()).expect("the read of an address backs the pool");
        auto const offset = ::fixy::offset_of(pool.bytes(backed), *p);
        CRUCIBLE_TEST_ASSERT(
            kTest, offset.is_some_and([&pool](auto first) noexcept { return first + 4096 <= pool.block_bytes(); }));
    }

    CRUCIBLE_TEST_ASSERT(kTest, vigil.compiled_iterations() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.context().pool().num_external() == 0);

    ::fixy::check::pass(kTest, "  test_dispatch_pool_bounds: PASSED\n");
}

}  // namespace test_vigil_dispatch
