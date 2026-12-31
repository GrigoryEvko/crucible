// The transaction log of a Vigil has one owner, the publish stage.
//
// on_region_ready opens, commits and activates a transaction for every
// region the publish stage publishes.  Vigil::rollback() used to write the
// same log from the foreground, so a rollback that ran while a region was
// in flight raced the publish stage on plain reads and writes.  The thread
// sanitizer preset reported that race on this test.
//
// The log now takes the publish stage's proof on every member, and the
// foreground rolls back by a job that runs on the publish stage between two
// publications.  This test keeps regions in flight while it rolls back, and
// under the thread sanitizer preset it runs with no report.  In every build
// it checks that a rollback still restores a region.  It also checks where
// a job runs: on its caller while no publish stage runs, and on the stage
// while one runs.  test_background_thread_handles checks that a region
// callback that waits on its own stage ends the process.

#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include "trace_rig.h"
#include "vigil_harness.h"

#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <thread>
#include <type_traits>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using crucible::SchemaHash;
using crucible::ShapeHash;

namespace {

// Each call on the stage gets its own proof, and the proof dies when the
// call returns.  A job or a callback that keeps the address of its proof
// keeps an invalid pointer, and no later use of it is legal C++, so no test
// runs one.  These assertions pin the shape that makes that true: the
// region callback and the call of a job each take a reference to a
// temporary proof that the caller builds for that call.
using Stage = crucible::BackgroundThread::PublishStage;
static_assert(std::is_same_v<crucible::BackgroundThread::RegionReadyCall,
                             ::fixy::CallRef<void(crucible::MakeRegionCtx const&, Stage const&,
                                                  crucible::BackgroundThread::PublishedRegion const&) noexcept>>);
static_assert(
    std::is_same_v<decltype(crucible::BackgroundThread::OwnerJob::call), ::fixy::CallRef<void(Stage const&) noexcept>>);
static_assert(!std::is_copy_constructible_v<Stage> && !std::is_move_constructible_v<Stage>);

constexpr uint32_t kOps = 8;
constexpr uint32_t kSignature = crucible::Vigil::ALIGNMENT_K;

struct OpData {
    crucible::TraceRing::Entry entry{};
    ::fixy::FixedArray<crucible::TensorMeta, 2> metas{};
    uint16_t n_metas = 0;
};

void* fake_ptr(uint32_t iter, uint32_t op) {
    return std::bit_cast<void*>(static_cast<std::uintptr_t>((iter + 1) * 0x100000 + (op + 1) * 0x1000));
}

// The program changes the size of its storages after each four iterations.  The guard words do
// not hold that size, so each iteration has the ops of the one before.  But two iterations with
// two sizes are not equal (crucible/RegionBase.h), so two calls of feed_one_region whose first
// iterations are four apart give two different regions, and a rollback goes from the second one
// to the first one.
constexpr uint32_t kIterationsOfOneSize = 4;

crucible::TensorMeta meta_at(uint32_t iter, void* data_ptr) {
    crucible::TensorMeta m{};
    m.storage_nbytes = uint64_t{4096} * (1 + iter / kIterationsOfOneSize);
    m.set_shape(::crucible::vector_tensor_shape(::crucible::tensor_dim(1024)));
    m.dtype = crucible::ScalarType::Float;
    m.device_type = crucible::DeviceType::CPU;
    m.device_idx = 0;
    m.layout = crucible::Layout::Strided;
    m.data_ptr = crucible::external_data_ptr(data_ptr);
    return m;
}

OpData op_at(uint32_t iter, uint32_t op_idx) {
    OpData made;
    made.entry.schema_hash = SchemaHash{0x300 + op_idx};
    made.entry.shape_hash = ShapeHash{0x400 + op_idx};
    made.entry.num_inputs = (op_idx == 0) ? 0 : 1;
    made.entry.num_outputs = 1;
    made.metas = ::fixy::build_fixed_array<crucible::TensorMeta, 2>([iter, op_idx](auto run) noexcept {
        uint16_t idx = 0;
        if (op_idx > 0) {
            auto input = run.get_mut(idx++).expect("a test reads an element at or past the count of its array");
            *input = meta_at(iter, fake_ptr(iter, op_idx - 1));
        }
        auto output = run.get_mut(idx++).expect("a test reads an element at or past the count of its array");
        *output = meta_at(iter, fake_ptr(iter, op_idx));
    });
    made.n_metas = static_cast<uint16_t>(made.entry.num_inputs + made.entry.num_outputs);
    return made;
}

// Two whole iterations and one signature-length head, the shortest input
// that makes the detector confirm a boundary and publish a region.
void feed_one_region(crucible::Vigil& vigil, uint32_t first_iter) {
    for (uint32_t iter = first_iter; iter < first_iter + 2; iter++) {
        for (uint32_t i = 0; i < kOps; i++) {
            auto recorded = op_at(iter, i);
            (void)crucible::test::record_synthetic(vigil, recorded.entry, recorded.metas, recorded.n_metas);
        }
    }
    for (uint32_t i = 0; i < kSignature; i++) {
        auto recorded = op_at(first_iter + 2, i);
        (void)crucible::test::record_synthetic(vigil, recorded.entry, recorded.metas, recorded.n_metas);
    }
}

[[noreturn]] void fail(::fixy::TextView what) { ::fixy::fatal("FAIL: {}\n", what); }

// Each rollback here is issued while the background thread may still be
// publishing the region fed just before it, so the log sees a rollback and
// a publication close together on every round.
void rollback_while_regions_are_in_flight() {
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    feed_one_region(vigil, 0);
    crucible::test::flush_and_wait_region_published(kTest, vigil);

    constexpr uint32_t kRounds = 24;
    for (uint32_t round = 1; round <= kRounds; ++round) {
        feed_one_region(vigil, round * 4);
        (void)vigil.rollback();
    }
    CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());

    // With the pipeline idle, two more regions leave one superseded entry,
    // and a rollback must restore it.
    feed_one_region(vigil, 1000);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
    feed_one_region(vigil, 1004);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
    if (!vigil.rollback()) fail("a rollback with a superseded transaction restored nothing");
}

// The publish stage sweeps the store of regions at each publication, and a
// rollback gives its region to the foreground between two publications.  Each
// round feeds a region, so the stage publishes and sweeps while the
// foreground rolls back, and then the foreground reads each op of the region
// that it holds.  The life of a region of BackgroundThread.h keeps the region
// in the store until the foreground writes its holders again.  A read of a
// freed region shows under the address sanitizer, and a race of the sweep and
// the read shows under the thread sanitizer preset.
void rollback_reads_its_region_while_the_store_sweeps() {
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    feed_one_region(vigil, 0);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    feed_one_region(vigil, 4);
    crucible::test::flush_and_wait_region_published(kTest, vigil);

    constexpr uint32_t kRounds = 32;
    uint32_t restored = 0;
    for (uint32_t round = 2; round < 2 + kRounds; ++round) {
        feed_one_region(vigil, round * 4);
        if (!vigil.rollback()) continue;
        ++restored;
        static_cast<void>(
            vigil.with_active_region(vigil.mint_producer_context(), [](crucible::RegionNode const& region) noexcept {
                for (const crucible::TraceEntry& op : region.ops.view()) {
                    const uint64_t schema = op.schema_hash.raw();
                    if (schema < 0x300 || schema >= 0x300 + kOps)
                        fail("a region read after a rollback holds a foreign op");
                }
            }));
    }
    CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
    if (restored == 0) fail("no rollback restored a region while regions were in flight");
}

void rollback_on_a_fresh_vigil() {
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    if (vigil.rollback()) fail("a rollback on an empty log restored a transaction");
}

// A background thread that never started has no publish stage, so a job
// runs on its caller, who owns the state while no stage runs.  Two jobs in
// a row show that the inline path gives the mailbox back.
void job_runs_on_the_caller_without_a_stage() {
    crucible::test::TraceRig rig{};
    const int runs = crucible::with_background_thread(
        ::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
        [](crucible::BackgroundThread const& /*background*/, auto stopped) noexcept {
            int count = 0;
            for (int round = 0; round < 2; ++round) {
                stopped.run_on_publish_stage(
                    [&count](crucible::BackgroundThread::PublishStageView&,
                             crucible::BackgroundThread::PublishStage const&) noexcept { ++count; });
            }
            return count;
        });
    if (runs != 2) fail("a job posted with no publish stage did not run on its caller");
}

template <class Handle>
std::thread::id thread_of_one_job(Handle& handle) {
    std::thread::id ran_on{};
    handle.run_on_publish_stage(
        [&ran_on](crucible::BackgroundThread::PublishStageView&,
                  crucible::BackgroundThread::PublishStage const&) noexcept { ran_on = std::this_thread::get_id(); });
    return ran_on;
}

// While the publish stage runs, a job runs on the stage's thread.  The
// stage opens its mailbox as its first act, so a job posted before that
// runs on the caller, and the loop waits for the first job the stage runs.
// After stop() the stage has closed the mailbox, and a job runs on its
// caller again.
template <class Stopped>
void check_thread_of_the_jobs(Stopped stopped) noexcept {
    auto running = std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()});

    const std::thread::id caller = std::this_thread::get_id();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30};
    bool ran_on_the_stage = false;
    while (!ran_on_the_stage && std::chrono::steady_clock::now() < deadline) {
        ran_on_the_stage = thread_of_one_job(running) != caller;
    }
    if (!ran_on_the_stage) fail("no job ran on the publish stage while it ran");

    auto stopped_again = std::move(running).stop();
    if (thread_of_one_job(stopped_again) != caller) fail("a job after stop() did not run on its caller");
}

void job_runs_on_the_stage_while_it_runs() {
    crucible::test::TraceRig rig{};
    crucible::with_background_thread(::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
                                     [](crucible::BackgroundThread const& /*background*/, auto stopped) noexcept {
                                         check_thread_of_the_jobs(std::move(stopped));
                                     });
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    job_runs_on_the_caller_without_a_stage();
    rollback_on_a_fresh_vigil();
    rollback_while_regions_are_in_flight();
    rollback_reads_its_region_while_the_store_sweeps();
    job_runs_on_the_stage_while_it_runs();
    ::fixy::check::pass(test, "test_transaction_owner: passed\n");
    return 0;
}
