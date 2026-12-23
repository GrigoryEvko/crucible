// A residual network of fifty layers, driven through the dispatch
// pipeline at production scale.  The shape is a stem, then four
// stages of three, four, six and three bottleneck blocks, then a
// classification head.  That comes to 175 operations and 25,557,032
// parameters, both of which are asserted below, and both of which
// match the reference implementation of this network.
//
// The pipeline under test is the whole of it: two recorded
// iterations, a detected boundary, then a thousand compiled ones.
//
// The test is several source files that compile as one unit.  This file
// includes each other file by name, so the unit compiles the Vigil one time.
// Each file also parses alone (crucible_test of test/CMakeLists.txt):
//
//   resnet.h                      the shared part
//   this file                     the run up to the memory plan, and main
//   ..._model.cpp                 the network builder and the op packets
//   ..._replay.cpp                the compiled replay

#include "resnet.h"

#include <crucible/Vigil.h>
#include "vigil_harness.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <cstdint>
#include <cstdio>

using namespace crucible;
using namespace test_resnet;

using test::flush_and_wait_region_published;

#include "test_resnet_model.cpp"
#include "test_resnet_replay.cpp"

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_resnet: ResNet-50 (He et al. 2015)\n");

    ResNet50 net;
    net.build(2);
    ::fixy::report(::fixy::Sink::Out, "  {} ops, {} params, {} param tensors, {} activations\n", net.ops.size(),
                   static_cast<unsigned long long>(net.params), static_cast<uint32_t>(net.np - 1),
                   static_cast<uint32_t>(net.na));

    CRUCIBLE_TEST_ASSERT(kTest, net.ops.size() == 175 && "the forward pass is 175 operations");
    CRUCIBLE_TEST_ASSERT(kTest, net.params == 25557032
                                    && "the parameter count must match the "
                                       "reference implementation");

    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    feed_iter(vigil, net.ops, 0);
    feed_iter(vigil, net.ops, 1);
    feed_trigger(vigil, net.ops, 2);
    flush_and_wait_region_published(kTest, vigil);

    static_cast<void>(vigil
                          .with_active_region(vigil.mint_producer_context(),
                                              [](RegionNode const& region) noexcept {
                                                  CRUCIBLE_TEST_ASSERT(kTest, region.plan.is_some());
                                                  MemoryPlan const& plan =
                                                      *region.plan.expect("the published region has a memory plan");
                                                  ::fixy::report(::fixy::Sink::Out,
                                                                 "  region: {} ops, pool {} B, {} slots ({} ext)\n",
                                                                 region.num_ops(),
                                                                 static_cast<unsigned long long>(plan.pool_bytes),
                                                                 plan.num_slots(), plan.num_external);
                                              })
                          .expect("the flush published a region"));

    align_and_complete_iteration(vigil, net.ops);
    run_compiled_iterations(vigil, net.ops);
    verify_data_flow(vigil, net.ops);

    ::fixy::check::pass(kTest, "test_resnet: PASSED\n");
    return 0;
}
