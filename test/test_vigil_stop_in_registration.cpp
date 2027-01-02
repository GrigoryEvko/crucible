// The end of a Vigil while its pipeline thread registers the process for the barrier
// of the trace ring (BackgroundThread::run_pipeline_).
//
// The registration waits for each CPU of the host when the process has some threads,
// and the create of the Vigil does not wait for it.  So a program can record, flush and
// end its Vigil before the registration ended.  Each case asks for one of these:
//   - a flush takes each op that the program recorded
//   - the end of the Vigil ends, and the process is registered behind it, because the
//     stop joins the thread that registers
//   - the region of a loop comes, as it does behind the registration
//
// A process registers one time in its life, so each round runs in a child of its own.
// The parent has one thread.  The child starts some threads that sleep, and then the
// registration takes some milliseconds on a host with many CPUs.  The child tells whether
// it came to its step before the registration ended.  Each round holds each check.  A case
// runs rounds until one of them was in time, and it says so when none was, because a small
// host can register faster than the step.  Each child has a limit, so a stop that stands
// turns the test red.  The test reads no clock.

#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/MemoryHelper.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/ProcessBarrier.h>

#include "vigil_harness.h"

#include <cstdint>
#include <utility>

namespace {

namespace fp = ::fixy::process;
using crucible::Vigil;
using ::fixy::concurrent::operator""_us;
using WaitPolicy = ::fixy::concurrent::SpinFor<20_us>;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// A child ends in some ten milliseconds.  The limit only ends a child that stands.
constexpr fp::WaitLimit kLimit{std::uint32_t{20000}};

// The most rounds of one case.  On a host with many CPUs, the first one is nearly always
// in time.
constexpr std::uint32_t kMostRounds = 16;

// The ends of a child with no failed check: its step came before the end of the
// registration, or behind it.
constexpr std::uint8_t kInTime = 0;
constexpr std::uint8_t kTooLate = 3;

// The ops of one iteration, and the iterations that give a region.
constexpr std::uint64_t kPeriod = 8;
constexpr std::uint32_t kIterations = 6;

[[nodiscard]] crucible::TensorMeta make_meta() noexcept {
    crucible::TensorMeta meta{};
    meta.set_shape(crucible::vector_tensor_shape(crucible::tensor_dim(1024)));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.data_ptr = crucible::external_data_ptr(nullptr);
    return meta;
}

// Records the ops of one iteration of a loop.
void record_iteration(Vigil& vigil) {
    for (std::uint64_t op = 0; op < kPeriod; ++op) {
        crucible::TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x100 + op};
        entry.shape_hash = crucible::ShapeHash{0x200 + op};
        entry.num_inputs = 1;
        entry.num_outputs = 1;
        ::fixy::FixedArray<crucible::TensorMeta, 2> const metas{make_meta(), make_meta()};
        CRUCIBLE_TEST_ASSERT(kTest, crucible::test::record_synthetic(vigil, entry, metas, 2));
    }
}

// What a child does with its Vigil before the end of it.
enum class Step : std::uint8_t {
    nothing,
    one_iteration,
    a_region,
};

// One round: a create, the step, and the end of the Vigil.  It ends the process with
// kInTime when the registration had not ended at the end of the step.
void run_round(Step step) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, !::foundation::os::has_process_barrier() && "the process registered before its Vigil");
    bool was_in_time = false;
    {
        Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
        if (step == Step::one_iteration) record_iteration(vigil);
        if (step == Step::a_region) {
            for (std::uint32_t iteration = 0; iteration < kIterations; ++iteration)
                record_iteration(vigil);
        }
        if (step != Step::nothing) {
            CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, vigil.flush_complete());
        }
        if (step == Step::a_region) CRUCIBLE_TEST_ASSERT(kTest, vigil.region_store_count() > 0);
        was_in_time = !::foundation::os::has_process_barrier();
    }
    // The stop joined the pipeline thread, so its registration ended.
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::os::has_process_barrier());
    fp::exit_now(kTest, was_in_time ? kInTime : kTooLate);
}

// The round in a child, beside three threads that sleep up to the end of the process.
//
// The first thread that a process starts through the base registers the process before
// its start, when the program wants the memory helper (src/fixy/os/FirstThreadBarrier.cpp).
// With one thread the registration waits for nothing.  A program such as PyTorch starts its
// threads past the base, and its registration then waits.  So the child turns the helper off,
// and it has some threads and no registration when its Vigil starts.
void run_child(Step step) noexcept {
    ::fixy::pages::set_memory_helper(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                     ::fixy::pages::MemoryHelper::off);
    ::fixy::concurrent::EventCount never{};
    auto const make_sleeper = [&never]() noexcept {
        return [&never](auto const& thread_ctx) noexcept {
            ::fixy::concurrent::wait_for<WaitPolicy>(thread_ctx, never, []() noexcept { return false; });
        };
    };
    ::fixy::thread::run_joined(::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, ::fixy::thread::ThreadOptions{},
                               make_sleeper(), make_sleeper(), make_sleeper(),
                               [step](auto const&) noexcept { run_round(step); })
        .expect("the test starts the threads of a round");
}

// Runs rounds of the case until one was in time.
void test_case(Step step, ::fixy::TextView name) {
    for (std::uint32_t round = 1; round <= kMostRounds; ++round) {
        fp::Child child =
            fp::spawn_child(kTest, [step]() noexcept { run_child(step); }).expect("the test starts a child");
        fp::ChildReport const report = fp::wait_within(std::move(child), kLimit).expect("the test waits for its child");
        CRUCIBLE_TEST_ASSERT(kTest, !report.is_ended_at_limit() && "the end of a Vigil stands in a registration");
        if (report.is_exit_with(kInTime)) {
            ::fixy::check::pass(kTest, "  {}: PASSED in round {}\n", name, round);
            return;
        }
        if (!report.is_exit_with(kTooLate))
            ::fixy::report(::fixy::Sink::Err, "the child wrote:\n{}\n", report.output());
        CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(kTooLate));
    }
    ::fixy::check::pass(kTest, "  [skipped] {}: this host registers before the step in each round\n", name);
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_vigil_stop_in_registration:\n");
    if (!::foundation::os::can_register_process_barrier()) {
        ::fixy::check::pass(kTest, "  [skipped] the kernel has no expedited barrier\n");
        return 0;
    }
    test_case(Step::nothing, "a destroy behind the create");
    test_case(Step::one_iteration, "one iteration, a flush and a destroy");
    test_case(Step::a_region, "a region, a flush and a destroy");
    ::fixy::check::pass(kTest, "test_vigil_stop_in_registration: ALL PASSED\n");
    return 0;
}
