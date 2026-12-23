#pragma once

// The shared part of test_end_to_end: the context of the test, the synthetic
// workload, the helpers that feed it to the trace ring and wait for the
// background thread, and the tests of each group.  The helpers and main are in
// test_end_to_end.cpp.  Each other source file of the test holds one group of
// tests, and test_end_to_end.cpp includes it by name.

#include <crucible/BackgroundThread.h>
#include <crucible/CrucibleContext.h>
#include <crucible/ForegroundCtx.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

#include "trace_rig.h"

#include <cstdint>

// The context of the test, which each check of the Check family takes.
inline constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace test_end_to_end {

// The views of the replay chain are minted on the thread that holds a
// Vigil's producer claim.  This test drives the context without a Vigil,
// so it takes that context from the test door.
inline constexpr crucible::VigilFgCtx kVigilForeground = ::foundation::effects::testing::foreground<crucible::Vigil>();

// The synthetic workload is a linear chain: op 0 has no input, and
// every later op consumes exactly the tensor its predecessor produced.
// Each tensor is a contiguous 1D float of 1024 elements, which is where
// the literal 4096 in the fill and bounds checks comes from.

inline constexpr uint32_t NUM_OPS = 8;

inline constexpr crucible::SchemaHash SCHEMA[NUM_OPS] = {
    crucible::SchemaHash{0x100}, crucible::SchemaHash{0x101}, crucible::SchemaHash{0x102}, crucible::SchemaHash{0x103},
    crucible::SchemaHash{0x104}, crucible::SchemaHash{0x105}, crucible::SchemaHash{0x106}, crucible::SchemaHash{0x107}};
inline constexpr crucible::ShapeHash SHAPE[NUM_OPS] = {
    crucible::ShapeHash{0x200}, crucible::ShapeHash{0x201}, crucible::ShapeHash{0x202}, crucible::ShapeHash{0x203},
    crucible::ShapeHash{0x204}, crucible::ShapeHash{0x205}, crucible::ShapeHash{0x206}, crucible::ShapeHash{0x207}};

crucible::TensorMeta make_meta(void* data_ptr);

// These addresses are never dereferenced.  They serve only as hash keys
// for the producer-consumer match, so any distinct non-null value does.
void* fake_ptr(uint32_t iter, uint32_t op);

// The position of an iteration of the synthetic workload.
using Iteration = ::fixy::Id<struct IterationTag, uint32_t>;

void feed_iteration(crucible::test::TraceRig& rig, Iteration iter);

// K is the length of the detector's signature, so feeding exactly the
// first K ops of an iteration is what presents it with a repeat.
void feed_trigger(crucible::test::TraceRig& rig, Iteration iter);

// The feeding thread has no other handshake with the background thread,
// so it spins on the processed counter until the drain has caught up
// with everything produced so far.  The spin cap turns a stalled
// background thread into a failed assertion instead of a hang.
void wait_processed(crucible::BackgroundThread const& bt, crucible::test::TraceRig const& rig);

// The newest region that the pipeline published, which its region callback
// stores on the publish stage.  A check reads it on the thread of the test.  The
// store keeps the last published region, so the newest region stays readable.
struct NewestRegion final {
    ::fixy::Atomic<crucible::ConstRegionLink> region{};

    void on_ready(crucible::MakeRegionCtx const& /*ctx*/, crucible::BackgroundThread::PublishStage const& /*stage*/,
                  crucible::BackgroundThread::PublishedRegion const& published) noexcept {
        region.store_release(crucible::ConstRegionLink::some(published.region));
    }
};

// A check of a test: it gets the rig, the thread of the pipeline that runs, the
// newest region of the pipeline, and the first region.
using RegionCheck = ::fixy::CallRef<void(crucible::test::TraceRig&, crucible::BackgroundThread const&,
                                         NewestRegion const&, crucible::DagRef<const crucible::RegionNode>) noexcept>;

// Runs a pipeline on the ops of the first region, and calls the check while the
// pipeline runs.  A boundary needs two matches to confirm, which is why three
// feeds are required rather than two.  The first iteration builds the
// signature, the second produces a candidate match, and the third's K-th
// matching op confirms the boundary.  Everything is queued before the pipeline
// starts, so the drain sees one complete stream and the outcome does not depend
// on how the two threads interleave.
void run_on_first_region(RegionCheck const& check);

// A region, its replay and a divergence (test_end_to_end_replay.cpp).
void test_pipeline_basic();
void test_pipeline_divergence();

// The pool behind the replay (test_end_to_end_pool.cpp).
void test_pipeline_data_flow();
void test_pipeline_pool_bounds();

// A second boundary (test_end_to_end_multi_iteration.cpp).
void test_pipeline_multi_iteration();

}  // namespace test_end_to_end
