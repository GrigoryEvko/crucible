// The barrier of the process of foundation/os/ProcessBarrier.h.
//
//   - A process with one thread registers, and two more registrations both give the proof, and each
//     proof runs the barrier.  test/fixy/test_memory_helper_cores.cpp has a process with two threads.
//   - A child of a fork runs the barrier with the registration of its parent.  The state of
//     the child says that the process is registered, so a kernel that dropped the
//     registration at a fork would refuse the barrier and end the child with another text.
//
// test/fixy/test_concurrent_asymmetric_fence.cpp runs the race of the store and the load that
// the barrier orders.

#include <foundation/os/ProcessBarrier.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Fatal.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;

// Registers the process and runs one barrier, or ends the process with the Errno of the kernel.
void run_registered_barrier() noexcept {
    os::register_process_barrier().match([](os::ProcessBarrier barrier) noexcept { barrier.run(); },
                                         [](os::Errno error) noexcept {
                                             core::fatal("the kernel refused the registration for the barrier: {}",
                                                         static_cast<std::uint16_t>(error));
                                         });
}

// The process has one thread here, so the registration of one thread is the first one.
void each_registration_gives_the_barrier(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, !os::has_process_barrier());
    os::register_process_barrier_of_one_thread();
    CRUCIBLE_TEST_ASSERT(test, os::has_process_barrier());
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
    each_registration_gives_the_barrier(test);
    a_child_of_a_fork_keeps_the_registration(test);
    pass(test, "test_os_process_barrier: all tests passed\n");
    return 0;
}
