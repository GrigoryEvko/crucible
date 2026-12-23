// A two-layer perceptron driven through the dispatch pipeline the way a
// frontend adapter would drive it, forward and backward:
//
//   input[4,8] → mm(weight1[8,4]) → relu → mm(weight2[4,2]) → output[4,2]
//
// No arithmetic happens here.  The tensors are metadata over fixed fake
// addresses, which is enough for the recorder to see the data flow, and
// the point is the transition from recording every op to replaying them
// out of the pool with nothing allocated per op.
//
// The test is several source files that compile as one unit.  This file
// includes each other file by name, so the unit compiles the Vigil one time.
// Each file also parses alone (crucible_test of test/CMakeLists.txt):
//
//   mlp_trace.h                   the shared part and the op table
//   this file                     the run up to the memory plan, and main
//   ..._ops.cpp                   the op packets
//   ..._replay.cpp                the compiled replay

#include "mlp_trace.h"

#include <crucible/Vigil.h>
#include "vigil_harness.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <cstdint>

namespace {

// The values of the plan that the summary reports.
struct PlanSummary {
    uint64_t pool_bytes = 0;
    uint64_t internal_slots = 0;
};

// Reports the region and its memory plan, and gives the values of the plan for
// the summary.
[[nodiscard]] PlanSummary report_region(crucible::RegionNode const& region) noexcept {
    ::fixy::report(::fixy::Sink::Out, "   BackgroundThread built RegionNode with {} ops\n", region.num_ops());
    CRUCIBLE_TEST_ASSERT(kTest, region.plan.is_some());
    crucible::MemoryPlan const& plan = *region.plan.expect("the published region has a memory plan");

    ::fixy::report(::fixy::Sink::Out, "\n── Memory Plan ──\n");
    ::fixy::report(::fixy::Sink::Out, "   Pool size: {} bytes\n", static_cast<unsigned long long>(plan.pool_bytes));
    ::fixy::report(::fixy::Sink::Out, "   Total slots: {}\n", plan.num_slots());
    ::fixy::report(::fixy::Sink::Out, "   External slots: {} (parameters)\n", plan.num_external);
    ::fixy::report(::fixy::Sink::Out, "   Internal slots: {} (activations — pre-allocated)\n",
                   plan.num_slots() - plan.num_external);

    ::fixy::report(::fixy::Sink::Out, "\n   Slot details:\n");
    uint32_t s = 0;
    for (const crucible::TensorSlot& slot : plan.slots.view()) {
        ::fixy::report(::fixy::Sink::Out, "     [{}] {}  {} bytes  birth=op{}  death=op{}", s,
                       slot.is_external ? ::fixy::TextView{"EXTERN"} : ::fixy::TextView{"INTERN"},
                       static_cast<unsigned long long>(slot.nbytes), slot.birth_op.raw(), slot.death_op.raw());
        if (!slot.is_external)
            ::fixy::report(::fixy::Sink::Out, "  offset={}", static_cast<unsigned long long>(slot.offset_bytes));
        ::fixy::report(::fixy::Sink::Out, "\n");
        s++;
    }
    return PlanSummary{.pool_bytes = plan.pool_bytes, .internal_slots = plan.num_slots() - plan.num_external};
}

}  // namespace

using namespace crucible;
using namespace test_mlp_trace;

using test::flush_and_wait_region_published;

#include "test_mlp_trace_ops.cpp"
#include "test_mlp_trace_replay.cpp"

int main() {
    ::fixy::report(::fixy::Sink::Out, "═══ Crucible MLP Training Simulation ═══\n\n");
    ::fixy::report(::fixy::Sink::Out, "Model: input[{},{}] -> mm -> relu -> mm -> output[{},{}]\n",
                   static_cast<long long>(BATCH), static_cast<long long>(IN_DIM), static_cast<long long>(BATCH),
                   static_cast<long long>(OUT_DIM));
    ::fixy::report(::fixy::Sink::Out, "Ops per iteration: {} (5 forward + 5 backward)\n\n", NUM_OPS);

    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    ::fixy::report(::fixy::Sink::Out, "── Iteration 0: RECORDING (building signature) ──\n");
    feed_iteration(vigil, 0);
    ::fixy::report(::fixy::Sink::Out, "   Recorded {} ops. Mode: RECORDING\n", NUM_OPS);

    ::fixy::report(::fixy::Sink::Out, "── Iteration 1: RECORDING (candidate match) ──\n");
    feed_iteration(vigil, 1);
    ::fixy::report(::fixy::Sink::Out, "   Recorded {} ops. Mode: RECORDING\n", NUM_OPS);

    // Three iterations are the minimum: the first builds a signature,
    // the second proposes it as a boundary, and the third confirms it.
    ::fixy::report(::fixy::Sink::Out, "── Trigger: feeding first {} ops of iter 2 ──\n", IterationDetector::K);
    feed_trigger(vigil, 2);

    flush_and_wait_region_published(kTest, vigil);

    ::fixy::report(::fixy::Sink::Out, "\n   >>> Iteration boundary detected! <<<\n");
    // The summary reports this plan.  The iterations after this read can
    // publish a different region, so the summary does not read the plan again.
    const PlanSummary summary =
        vigil
            .with_active_region(vigil.mint_producer_context(),
                                [](RegionNode const& region) noexcept { return report_region(region); })
            .expect("the flush published a region");
    const uint64_t pool_bytes = summary.pool_bytes;
    const uint64_t internal_slots = summary.internal_slots;

    activate_compiled_mode(vigil);
    run_compiled_iterations(vigil);
    verify_data_flow(vigil);

    ::fixy::report(::fixy::Sink::Out, "\n═══ Summary ═══\n");
    ::fixy::report(::fixy::Sink::Out, "Total compiled iterations: {}\n", vigil.compiled_iterations());
    ::fixy::report(::fixy::Sink::Out, "Divergences: {}\n", vigil.diverged_count());
    ::fixy::report(::fixy::Sink::Out, "Pool bytes: {} (vs eager: ~{} per iteration)\n",
                   static_cast<unsigned long long>(pool_bytes),
                   static_cast<unsigned long long>(internal_slots) * BATCH * HIDDEN * 4);
    ::fixy::report(::fixy::Sink::Out, "Mode: {}\n",
                   vigil.context().is_compiled() ? ::fixy::TextView{"COMPILED"} : ::fixy::TextView{"RECORDING"});
    ::fixy::check::pass(kTest, "\ntest_mlp_trace: PASSED\n");
    return 0;
}
