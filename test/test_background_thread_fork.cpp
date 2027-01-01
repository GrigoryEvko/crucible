// A child of a fork has a copy of the pipeline of its parent, and no thread that runs it.
//
// PyTorch forks for its data loaders, so a child can call each door of the foreground.  No door waits
// there for a stage of the parent:
//   - a flush with an op that no stage processed gives forked_child
//   - a flush with no such op gives Unit
//   - a rollback gives false
//   - a job for the publish stage ends the process with a text, because its caller needs the job
//   - the end of the Vigil joins no thread
// A pipeline that starts in the child runs there, and its flush waits for it.
//
// Each child has a limit.  A door that waits with no end reaches it, and the wait ends the child, so a
// red test leaves no process behind.  No case reads the clock for another reason.

#include <crucible/BackgroundThread.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <foundation/Platform.h>
#include <foundation/core/Algorithms.h>
#include <foundation/effects/Effect.h>

#include "trace_rig.h"
#include "vigil_harness.h"

#include <cstdint>
#include <utility>

namespace {

namespace fp = ::fixy::process;
using crucible::BackgroundThread;
using crucible::FlushRefusal;
using crucible::MetaIndex;
using crucible::TraceRing;
using crucible::Vigil;
using crucible::test::TraceRig;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// A child that waits for nothing ends in some milliseconds.
constexpr fp::WaitLimit kLimit{std::uint32_t{20000}};

[[nodiscard]] ::fixy::InitLoadCtx startup() noexcept {
    return ::fixy::InitLoadCtx{::foundation::effects::testing::init()};
}

// Runs the body in a child, and gives the report of its end.
template <class Body>
[[nodiscard]] fp::ChildReport run_in_a_child(Body const& body) {
    fp::Child child = fp::spawn_child(kTest, body).expect("the test starts a child");
    fp::ChildReport report = fp::wait_within(std::move(child), kLimit).expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kTest, !report.is_ended_at_limit() && "a door waits with no end in a child of a fork");
    return report;
}

// The same for a body that ends with no failed check.
template <class Body>
void require_in_a_child(Body const& body) {
    fp::ChildReport const report = run_in_a_child(body);
    if (!report.is_exit_with(0)) ::fixy::report(::fixy::Sink::Err, "the child wrote:\n{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
}

void record_one_op(TraceRig& rig) {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{0x700};
    entry.shape_hash = crucible::ShapeHash{0x800};
    CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, MetaIndex::none()));
}

[[nodiscard]] bool is_refused_as_a_child(crucible::FlushResult const& result) noexcept {
    return result.is_err_and([](FlushRefusal why) noexcept { return why == FlushRefusal::forked_child; });
}

// This case and the next one come first, while the process has one thread.  A sanitizer refuses a
// thread in a child of a process with some threads.
void test_a_pipeline_of_the_child_runs() {
    require_in_a_child([] noexcept {
        TraceRig rig{};
        crucible::with_background_thread(
            kTest.cap().alloc, rig.ring_side(), rig.log_side(), {},
            [&rig](BackgroundThread const& bt, auto stopped) noexcept {
                auto running = std::move(stopped).start(startup());
                record_one_op(rig);
                CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                bool has_run = false;
                running.run_on_publish_stage(
                    [&has_run](BackgroundThread::PublishStageView& /*view*/,
                               BackgroundThread::PublishStage const& /*stage*/) noexcept { has_run = true; });
                CRUCIBLE_TEST_ASSERT(kTest, has_run);
                static_cast<void>(std::move(running).stop());
            });
    });
    ::fixy::check::pass(kTest, "  test_a_pipeline_of_the_child_runs: PASSED\n");
}

// The parent builds the object and starts no pipeline, and the child starts one.  The run belongs to
// the child, so the flush of the child waits for it.
void test_a_start_in_the_child_of_the_builder() {
    TraceRig rig{};
    crucible::with_background_thread(
        kTest.cap().alloc, rig.ring_side(), rig.log_side(), {},
        [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            fp::Child child = fp::spawn_child(kTest, [&rig, &bt, handle = std::move(stopped)]() mutable noexcept {
                                  auto running = std::move(handle).start(startup());
                                  record_one_op(rig);
                                  CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
                                  CRUCIBLE_TEST_ASSERT(kTest, bt.total_processed.load_acquire() == 1);
                                  static_cast<void>(std::move(running).stop());
                              }).expect("the test starts a child");
            fp::ChildReport const report =
                fp::wait_within(std::move(child), kLimit).expect("the test waits for its child");
            if (!report.is_exit_with(0)) ::fixy::report(::fixy::Sink::Err, "the child wrote:\n{}\n", report.output());
            CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
        });
    ::fixy::check::pass(kTest, "  test_a_start_in_the_child_of_the_builder: PASSED\n");
}

// The child records the op itself, so no stage can process it before the flush.
void test_a_flush_in_a_child_gives_forked_child() {
    TraceRig rig{};
    crucible::with_background_thread(
        kTest.cap().alloc, rig.ring_side(), rig.log_side(), {},
        [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(startup());
            record_one_op(rig);
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            require_in_a_child([&rig, &bt] noexcept {
                CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok() && "the parent processed each op before the fork");
                record_one_op(rig);
                CRUCIBLE_TEST_ASSERT(kTest, is_refused_as_a_child(bt.flush(kTest)));
            });
            // The parent goes on with its own pipeline.
            record_one_op(rig);
            CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok());
            static_cast<void>(std::move(running).stop());
        });
    ::fixy::check::pass(kTest, "  test_a_flush_in_a_child_gives_forked_child: PASSED\n");
}

// The fork comes in the first fill of the metadata log, which takes about 10 ms with small pages.  The
// pipeline processed the op before it.  No thread of the child ends that fill, so its flush waits for
// the count of the ops alone.
void test_a_flush_in_a_child_waits_for_no_fill() {
    TraceRig rig{MetaIndex{0}, crucible::MetaLog::DEFAULT_BUDGET, crucible::LogPages::small};
    crucible::with_background_thread(kTest.cap().alloc, rig.ring_side(), rig.log_side(), {},
                                     [&rig](BackgroundThread const& bt, auto stopped) noexcept {
                                         auto running = std::move(stopped).start(startup());
                                         record_one_op(rig);
                                         while (bt.total_processed.load_acquire() != 1)
                                             CRUCIBLE_SPIN_PAUSE;
                                         require_in_a_child(
                                             [&bt] noexcept { CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_ok()); });
                                         static_cast<void>(std::move(running).stop());
                                     });
    ::fixy::check::pass(kTest, "  test_a_flush_in_a_child_waits_for_no_fill: PASSED\n");
}

// After a stop in the parent, no thread owns the state of the publish stage, also in the child.  So the
// flush tells the stop, and a job runs on its caller.
void test_a_child_of_a_stopped_pipeline() {
    TraceRig rig{};
    crucible::with_background_thread(
        kTest.cap().alloc, rig.ring_side(), rig.log_side(), {},
        [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            auto running = std::move(stopped).start(startup());
            auto stopped_again = std::move(running).stop();
            require_in_a_child([&rig, &bt, &stopped_again] noexcept {
                record_one_op(rig);
                CRUCIBLE_TEST_ASSERT(kTest, bt.flush(kTest).is_err_and([](FlushRefusal why) noexcept {
                    return why == FlushRefusal::pipeline_stopped;
                }));
                bool has_run = false;
                stopped_again.run_on_publish_stage(
                    [&has_run](BackgroundThread::PublishStageView& /*view*/,
                               BackgroundThread::PublishStage const& /*stage*/) noexcept { has_run = true; });
                CRUCIBLE_TEST_ASSERT(kTest, has_run);
            });
        });
    ::fixy::check::pass(kTest, "  test_a_child_of_a_stopped_pipeline: PASSED\n");
}

void test_a_job_in_a_child_ends_the_process() {
    TraceRig rig{};
    crucible::with_background_thread(
        kTest.cap().alloc, rig.ring_side(), rig.log_side(), {},
        [](BackgroundThread const& /*bt*/, auto stopped) noexcept {
            auto running = std::move(stopped).start(startup());
            fp::ChildReport const report = run_in_a_child([&running] noexcept {
                running.run_on_publish_stage([](BackgroundThread::PublishStageView& /*view*/,
                                                BackgroundThread::PublishStage const& /*stage*/) noexcept {});
            });
            CRUCIBLE_TEST_ASSERT(kTest, !report.is_exit_with(0));
            CRUCIBLE_TEST_ASSERT(
                kTest, ::foundation::core::find(report.output(),
                                                ::fixy::TextView{"a job of the publish stage in a child of a fork"})
                           .is_some());
            static_cast<void>(std::move(running).stop());
        });
    ::fixy::check::pass(kTest, "  test_a_job_in_a_child_ends_the_process: PASSED\n");
}

// Records some ops of a loop of six ops with no tensor.
void record_ops(Vigil& vigil, std::uint32_t count) {
    ::fixy::FixedArray<crucible::TensorMeta, 1> const no_records{};
    for (std::uint32_t op = 0; op < count; ++op) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x300 + op % 6};
        entry.shape_hash = crucible::ShapeHash{0x500 + op % 6};
        CRUCIBLE_TEST_ASSERT(kTest, crucible::test::record_synthetic(vigil, entry, no_records, 0));
    }
}

// The first child calls each waiting door of its copy of the Vigil, and the second one ends its copy.
void test_a_vigil_in_a_child() {
    ::fixy::Box<Vigil> vigil = ::fixy::mint_box_built<Vigil>(
        kTest.cap().alloc, []() noexcept { return crucible::mint_vigil(startup(), Vigil::Config{}); });
    record_ops(*vigil, 40);
    CRUCIBLE_TEST_ASSERT(kTest, vigil->flush(kTest).is_ok());
    require_in_a_child([&vigil] noexcept {
        record_ops(*vigil, 1);
        CRUCIBLE_TEST_ASSERT(kTest, is_refused_as_a_child(vigil->flush(kTest)));
        CRUCIBLE_TEST_ASSERT(kTest, !vigil->flush_complete());
        CRUCIBLE_TEST_ASSERT(kTest, !vigil->rollback());
    });
    // The Vigil of the parent goes on.
    record_ops(*vigil, 6);
    CRUCIBLE_TEST_ASSERT(kTest, vigil->flush(kTest).is_ok());
    require_in_a_child([&vigil] noexcept { ::fixy::Box<Vigil> const ended = std::move(vigil); });
    ::fixy::check::pass(kTest, "  test_a_vigil_in_a_child: PASSED\n");
}

}  // namespace

int main() {
    test_a_pipeline_of_the_child_runs();
    test_a_start_in_the_child_of_the_builder();
    test_a_flush_in_a_child_gives_forked_child();
    test_a_flush_in_a_child_waits_for_no_fill();
    test_a_child_of_a_stopped_pipeline();
    test_a_job_in_a_child_ends_the_process();
    test_a_vigil_in_a_child();
    ::fixy::check::pass(kTest, "test_background_thread_fork: all groups passed\n");
    return 0;
}
