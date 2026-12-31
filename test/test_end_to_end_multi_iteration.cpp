// A second boundary of test_end_to_end.

#include "context_rig.h"
#include "end_to_end.h"

#include <crucible/CrucibleContext.h>
#include <crucible/BackgroundThread.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <atomic>
#include <cstdint>
#include <cstdio>

using namespace crucible;

namespace test_end_to_end {

namespace {

// The second boundary costs less than the first.  Once the signature is
// confirmed the next match fires immediately, and the background thread
// keeps the K trigger ops as the opening of the next trace rather than
// discarding them.  So the feed here completes that partial iteration
// before starting a fresh one.
void check_second_region(crucible::test::TraceRig& rig, BackgroundThread const& bt, NewestRegion const& newest,
                         DagRef<const RegionNode> region1) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, region1->num_ops() == NUM_OPS);

    // The loop starts at K because the background thread already holds
    // the first K ops of this iteration from the trigger feed above.
    for (uint32_t i = IterationDetector::K; i < NUM_OPS; i++) {
        TraceRing::Entry e{};
        e.schema_hash = SCHEMA[i];
        e.shape_hash = SHAPE[i];
        e.num_inputs = 1;
        e.num_outputs = 1;

        // The storages of this iteration are larger than the ones of the first.  An equal
        // iteration would get the first region again (crucible/RegionBase.h).
        const auto make_larger = [](uint32_t op) noexcept {
            TensorMeta meta = make_meta(fake_ptr(2, op));
            meta.storage_nbytes += 64;
            return meta;
        };
        const ::fixy::FixedArray<TensorMeta, 2> metas{make_larger(i - 1), make_larger(i)};

        auto ms = rig.append_metas(metas.view());
        CRUCIBLE_TEST_ASSERT(kTest, ms.is_valid());
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(e, ms));
    }

    feed_iteration(rig, Iteration{3});
    feed_trigger(rig, Iteration{4});

    wait_processed(bt, rig);
    const DagRef<const RegionNode> region2 =
        newest.region.load_acquire().expect("BackgroundThread did not produce a second region");
    CRUCIBLE_TEST_ASSERT(kTest, !::fixy::same_object(region2, region1) && "Second boundary did not fire");
    CRUCIBLE_TEST_ASSERT(kTest, region2->num_ops() == NUM_OPS);
    CRUCIBLE_TEST_ASSERT(kTest, region2->plan.is_some());

    crucible::test::LeaseRig leases{::foundation::effects::testing::test().alloc, region2};
    CrucibleContext ctx{::foundation::effects::testing::test().alloc, leases.held};
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(leases.source()).is_ok());
    const auto replayed = ctx.with_compiled([](CompiledScope& scope) noexcept {
        for (uint32_t i = 0; i < NUM_OPS; i++) {
            const ReplayStatus s = scope.advance(SCHEMA[i], SHAPE[i]).status();
            if (i < NUM_OPS - 1) {
                CRUCIBLE_TEST_ASSERT(kTest, s == ReplayStatus::MATCH);
            } else {
                CRUCIBLE_TEST_ASSERT(kTest, s == ReplayStatus::COMPLETE);
            }
        }
    });
    CRUCIBLE_TEST_ASSERT(kTest, replayed.is_some());
    CRUCIBLE_TEST_ASSERT(kTest, ctx.compiled_iterations() == 1);

    ctx.deactivate();
}

}  // namespace

void test_pipeline_multi_iteration() {
    run_on_first_region(RegionCheck::of<&check_second_region>());
    ::fixy::check::pass(kTest, "  test_pipeline_multi_iteration: PASSED\n");
}

}  // namespace test_end_to_end
