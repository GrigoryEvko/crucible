// The barrier of the process of foundation/os/ProcessBarrier.h.
//
//   - A process with one thread registers, and two more registrations both give the proof, and each
//     proof runs the barrier.  test/fixy/test_memory_helper_cores.cpp has a process with two threads.
//   - A child of a fork runs the barrier with the registration of its parent.  The state of
//     the child says that the process is registered, so a kernel that dropped the
//     registration at a fork would refuse the barrier and end the child with another text.
//   - The question if the process has one thread names no path: a filter ends a child that reads the
//     state of a file.  When a filter refuses the question with eperm or enosys, the folder of the
//     threads answers, and when that read fails too, nothing registers.  After einval, the answer of
//     the kernel for more threads, nothing registers, and the folder does not answer.
//
// test/fixy/test_concurrent_asymmetric_fence.cpp runs the race of the store and the load that
// the barrier orders.

#include <foundation/os/ProcessBarrier.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <foundation/core/Fatal.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include "../filtered_call.h"

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::crucible::test::FilteredSyscall;
using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;

// The exit code of a child on a host that refuses the filter.
constexpr std::uint8_t kNoFilter = 4;

// Each call of one kind, whatever its arguments are.
[[nodiscard]] ::crucible::test::FilteredCall each_call_of(FilteredSyscall call,
                                                          ::fixy::Option<os::Errno> error = {}) noexcept {
    return {.call = call, .mask = 0, .error = error};
}

// What the registration of one thread leaves.
enum class Registration : std::uint8_t {
    none,
    made,
};

// What a child with no thread of its program gets.  The runtime of ThreadSanitizer starts a thread of its own in
// the child of a fork, so the child has two threads there.
#if defined(__SANITIZE_THREAD__)
constexpr Registration kOfOneThread = Registration::none;
#else
constexpr Registration kOfOneThread = Registration::made;
#endif

// Runs the filters and then the registration of one thread in a child with no registration, which must then
// have the expected one.
template <class Filters>
void expect_registration_behind(TestRunnerCtx const& test, Filters filters, Registration expected,
                                ::fixy::TextView name) {
    CRUCIBLE_TEST_ASSERT(test, !os::has_process_barrier());
    ::fixy::process::Child child =
        ::fixy::process::spawn_child(test, [&test, filters, expected]() noexcept {
            if (!filters()) ::fixy::process::exit_now(test, kNoFilter);
            os::register_process_barrier_of_one_thread();
            CRUCIBLE_TEST_ASSERT(test, os::has_process_barrier() == (expected == Registration::made));
        }).expect("the test starts a child");
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(std::move(child)).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        ::fixy::report(::fixy::Sink::Err, "  {}: [skipped] the host refuses a filter of system calls\n", name);
        return;
    }
    if (!report.is_exit_with(0)) ::fixy::report(::fixy::Sink::Err, "the child wrote:\n{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    pass(test, "  {}: PASSED\n", name);
}

// The child is not dumpable, so a tracer of its paths could not read the path of such a question.
void question_reads_no_file(TestRunnerCtx const& test) {
    expect_registration_behind(
        test, []() noexcept { return ::crucible::test::end_process_at(each_call_of(FilteredSyscall::statx)); },
        kOfOneThread, "question_reads_no_file");
}

// The filter of a container refuses unshare with each flag, with eperm or with enosys.
void refused_question_reads_the_folder(TestRunnerCtx const& test) {
    for (os::Errno const error : ::fixy::FixedArray<os::Errno, 2>{os::Errno::eperm, os::Errno::enosys}) {
        auto const refuse_unshare = [error]() noexcept {
            return ::crucible::test::filter_call(each_call_of(FilteredSyscall::unshare, ::fixy::some(error)));
        };
        auto const refuse_both = [refuse_unshare]() noexcept {
            auto const refused = ::fixy::some(os::Errno::eacces);
            return refuse_unshare() && ::crucible::test::filter_call(each_call_of(FilteredSyscall::statx, refused));
        };
        expect_registration_behind(test, refuse_unshare, kOfOneThread, "refused_question_reads_the_folder");
        expect_registration_behind(test, refuse_both, Registration::none, "unknown_count_registers_nothing");
    }
}

// The answer einval is "more threads", so the folder does not answer after it.  The process of this child
// has one thread, so the folder would say "one thread".
void refusal_of_the_kernel_is_an_answer(TestRunnerCtx const& test) {
    auto const answer_more_threads = []() noexcept {
        return ::crucible::test::filter_call(each_call_of(FilteredSyscall::unshare, ::fixy::some(os::Errno::einval)));
    };
    expect_registration_behind(test, answer_more_threads, Registration::none, "refusal_of_the_kernel_is_an_answer");
}

// Registers the process and runs one barrier, or ends the process with the Errno of the kernel.
void run_registered_barrier() noexcept {
    os::register_process_barrier().match([](os::ProcessBarrier barrier) noexcept { barrier.run(); },
                                         [](os::Errno error) noexcept {
                                             core::fatal("the kernel refused the registration for the barrier: {}",
                                                         static_cast<std::uint16_t>(error));
                                         });
}

// The process has one thread here, so the registration of one thread is the first one.
// The question of the kernel registers nothing, and no proof exists before the registration.
void each_registration_gives_the_barrier(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, !os::has_process_barrier());
    CRUCIBLE_TEST_ASSERT(test, os::can_register_process_barrier());
    CRUCIBLE_TEST_ASSERT(test, !os::has_process_barrier() && os::find_process_barrier().is_none());
    os::register_process_barrier_of_one_thread();
    CRUCIBLE_TEST_ASSERT(test, os::has_process_barrier());
    CRUCIBLE_TEST_ASSERT(test, os::can_register_process_barrier());
    os::find_process_barrier().expect("a registered process has the barrier").run();
    run_registered_barrier();
    run_registered_barrier();
    pass(test, "  each_registration_gives_the_barrier: PASSED\n");
}

void a_child_of_a_fork_keeps_the_registration(TestRunnerCtx const& test) {
    run_registered_barrier();
    expect_dies(
        test,
        []() noexcept {
            run_registered_barrier();
            core::fatal("the child ran the barrier of its parent");
        },
        "the child ran the barrier of its parent");
    pass(test, "  a_child_of_a_fork_keeps_the_registration: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    // These children need a parent with no registration, so they come first.
    question_reads_no_file(test);
    refused_question_reads_the_folder(test);
    refusal_of_the_kernel_is_an_answer(test);
    each_registration_gives_the_barrier(test);
    a_child_of_a_fork_keeps_the_registration(test);
    pass(test, "test_os_process_barrier: all tests passed\n");
    return 0;
}
