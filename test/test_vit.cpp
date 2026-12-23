// A mini vision transformer driven through the dispatch pipeline: a patch
// embedding, one transformer layer and a classification head, forward and
// backward.  test_vit_ops.cpp gives the op table.
//
// The test is several source files that compile as one unit.  This file
// includes each other file by name, so the unit compiles the Vigil one time.
// Each file also parses alone (crucible_test of test/CMakeLists.txt):
//
//   vit.h                         the shared part
//   this file                     the run up to the memory plan, and main
//   ..._ops.cpp                   the op table and the op packets
//   ..._replay.cpp                the compiled replay

#include "vit.h"

#include <crucible/Vigil.h>
#include "vigil_harness.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <cstdint>

namespace {

// Reports the region and its memory plan, and gives the bytes of its pool.
[[nodiscard]] uint64_t report_region(crucible::RegionNode const& region) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, region.plan.is_some());
    crucible::MemoryPlan const& plan = *region.plan.expect("the published region has a memory plan");

    ::fixy::report(::fixy::Sink::Out, "── Region ──\n");
    ::fixy::report(::fixy::Sink::Out, "   {} ops | pool {} bytes\n", region.num_ops(),
                   static_cast<unsigned long long>(plan.pool_bytes));
    ::fixy::report(::fixy::Sink::Out, "   {} slots: {} external + {} internal\n", plan.num_slots(), plan.num_external,
                   plan.num_slots() - plan.num_external);

    ::fixy::report(::fixy::Sink::Out, "\n   Key lifetimes (saved for backward):\n");
    uint32_t s = 0;
    for (const crucible::TensorSlot& sl : plan.slots.view()) {
        // A span of more than ten ops separates an activation held for
        // the backward pass from an ordinary short-lived intermediate.
        if (!sl.is_external && sl.death_op.raw() - sl.birth_op.raw() > 10)
            ::fixy::report(::fixy::Sink::Out, "     slot {}: birth=op{} death=op{} ({} bytes)\n", s, sl.birth_op.raw(),
                           sl.death_op.raw(), static_cast<unsigned long long>(sl.nbytes));
        s++;
    }
    return plan.pool_bytes;
}

}  // namespace

using namespace crucible;
using namespace test_vit;

using test::flush_and_wait_region_published;

#include "test_vit_ops.cpp"
#include "test_vit_replay.cpp"

int main() {
    ::fixy::report(::fixy::Sink::Out, "═══ ViT Training Simulation ═══\n\n");
    ::fixy::report(::fixy::Sink::Out, "Mini-ViT: patch_embed → 1 transformer layer → cls_head\n");
    ::fixy::report(::fixy::Sink::Out, "  batch={}  seq={}  hidden={}  mlp={}  classes={}\n", static_cast<long long>(B),
                   static_cast<long long>(SEQ), static_cast<long long>(D), static_cast<long long>(MLP),
                   static_cast<long long>(CL));
    ::fixy::report(::fixy::Sink::Out, "Ops/iteration: {} (19 fwd + 11 bwd)\n\n", NUM_OPS);

    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    feed_iteration(vigil, 0);
    feed_iteration(vigil, 1);
    feed_trigger(vigil, 2);
    flush_and_wait_region_published(kTest, vigil);

    // The summary reports the pool of this plan.  The iterations after this
    // read can publish a different region, so the summary does not read the
    // plan again.
    const uint64_t pool_bytes =
        vigil
            .with_active_region(vigil.mint_producer_context(),
                                [](RegionNode const& region) noexcept { return report_region(region); })
            .expect("the flush published a region");

    align_and_complete_iteration(vigil);
    const double ns_op = run_compiled_iterations(vigil);
    verify_attention_data_flow(vigil);

    ::fixy::report(::fixy::Sink::Out, "\n═══ Summary ═══\n");
    ::fixy::report(::fixy::Sink::Out, "Pool: {} bytes | Compiled: {} iters | {} ns/op\n",
                   static_cast<unsigned long long>(pool_bytes), vigil.compiled_iterations(), ns_op);
    ::fixy::check::pass(kTest, "\ntest_vit: PASSED\n");
    return 0;
}
