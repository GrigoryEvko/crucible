// Death tests of the abort door of foundation/os/Abort.h.  Each case runs the
// abort in a child of the child door of fixy/os/Process.h and reads its end.
//
//   - The child ends by the signal 6 with the core flag of the kernel.  The
//     child door makes each child not dumpable, so the kernel writes no core
//     dump, and a child that calls abort of the C library ends with the same
//     signal and the same core flag.
//   - A handler of SIGABRT runs first, on the thread of the call, and then the
//     child ends by the signal 6.
//   - A handler that does not return ends the child with its own exit code.
//   - A child that ignores SIGABRT, and a child that blocks it, end by the
//     signal 6 too.

#include <foundation/os/Abort.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/SignalTesting.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Atomic.h>
#include <foundation/os/SignalDoor.h>

#include <cstdint>
#include <utility>

namespace {

namespace fp = ::fixy::process;
namespace os = ::foundation::os;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The exit code of a child whose handler of SIGABRT does not return.
constexpr std::uint8_t kHandlerExitCode = 42;

// The thread that called the abort in a child, which the handler compares
// with its own thread.
constinit ::foundation::core::Atomic<std::uint32_t> g_aborting_thread{std::uint32_t{0}};

// Starts a child that runs BODY, and gives its report after its end.
template <class Body>
[[nodiscard]] fp::ChildReport run_child(Body&& body) {
    fp::Child child = fp::spawn_child(kTest, std::forward<Body>(body)).expect("the test starts a child");
    return fp::wait(std::move(child)).expect("the test waits for its child");
}

// The id of the calling thread.
[[nodiscard]] std::uint32_t calling_thread() noexcept { return static_cast<std::uint32_t>(fp::current_thread(kTest)); }

// Puts ACTION on SIGABRT in the child.
void put_abort_action(os::KernelSignalAction const& action) noexcept {
    static_cast<void>(
        os::exchange_signal_action(::fixy::signal::mint_test_signal_key(kTest), os::SignalNumber::abort, action)
            .expect("the kernel takes the action of the test"));
}

// The handler of SIGABRT that returns: it writes a line that names the thread
// that runs it.
void report_abort(os::SignalNumber /*number*/, os::SignalInfo const& /*info*/,
                  os::SignalContext& /*context*/) noexcept {
    bool const is_calling_thread = calling_thread() == g_aborting_thread.load_acquire();
    ::fixy::report(::fixy::Sink::Err, "the handler of SIGABRT ran on {}\n",
                   is_calling_thread ? ::fixy::TextView{"the calling thread"} : ::fixy::TextView{"another thread"});
}

// The handler of SIGABRT that does not return, as the abort probe of the
// tests: it ends the child with its own code.
void exit_on_abort(os::SignalNumber /*number*/, os::SignalInfo const& /*info*/,
                   os::SignalContext& /*context*/) noexcept {
    fp::exit_now(kTest, kHandlerExitCode);
}

// Runs the abort of the door in the child, from the calling thread.
void abort_from_this_thread() noexcept {
    g_aborting_thread.store_release(calling_thread());
    os::abort_process();
}

void abort_of_the_c_library() noexcept;

// The door ends the child by the signal 6, and the core flag is the flag of an
// abort of the C library under the same child.
void test_abort_ends_by_the_signal_with_the_core_flag() {
    fp::ChildReport const door = run_child([] noexcept { os::abort_process(); });
    fp::ChildReport const library = run_child([] noexcept { abort_of_the_c_library(); });
    CRUCIBLE_TEST_ASSERT(kTest, door.is_signaled_by(os::kAbortSignal));
    CRUCIBLE_TEST_ASSERT(kTest, library.is_signaled_by(os::kAbortSignal));
    CRUCIBLE_TEST_ASSERT(kTest, door.end().has_core_dump == library.end().has_core_dump);
    CRUCIBLE_TEST_ASSERT(kTest, !door.end().has_core_dump);
}

// A handler of SIGABRT runs one time, on the thread of the call, and the
// child then ends by the signal 6.  The output starts with the line of the
// handler and holds it one time.  qemu-user writes a line of its own after it
// when the guest ends by a signal.
void test_handler_runs_first() {
    fp::ChildReport const report = run_child([] noexcept {
        put_abort_action(os::signal_action_of(&report_abort, 0, os::SignalMask::empty()));
        abort_from_this_thread();
    });
    constexpr ::fixy::TextView kHandlerLine{"the handler of SIGABRT ran on the calling thread\n"};
    CRUCIBLE_TEST_ASSERT(kTest, report.is_signaled_by(os::kAbortSignal));
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::starts_with(report.output(), kHandlerLine));
    CRUCIBLE_TEST_ASSERT(kTest,
                         ::fixy::find(report.output().suffix_after(kHandlerLine.size()), kHandlerLine).is_none());
}

// A handler that does not return ends the child before the default action.
void test_handler_that_does_not_return() {
    fp::ChildReport const report = run_child([] noexcept {
        put_abort_action(os::signal_action_of(&exit_on_abort, 0, os::SignalMask::empty()));
        os::abort_process();
    });
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(kHandlerExitCode));
}

// A child that ignores SIGABRT ends by the signal 6: the door puts back the
// default action.
void test_ignored_signal() {
    fp::ChildReport const report = run_child([] noexcept {
        put_abort_action(os::ignored_signal_action());
        os::abort_process();
    });
    CRUCIBLE_TEST_ASSERT(kTest, report.is_signaled_by(os::kAbortSignal));
}

// A child that blocks SIGABRT ends by the signal 6: the door unblocks it in
// the calling thread.
void test_blocked_signal() {
    fp::ChildReport const report = run_child([] noexcept {
        static_cast<void>(os::change_signal_mask(::fixy::signal::mint_test_signal_key(kTest),
                                                 os::SignalMaskChange::block,
                                                 os::SignalMask::of(os::SignalNumber::abort))
                              .expect("the kernel blocks the signal"));
        os::abort_process();
    });
    CRUCIBLE_TEST_ASSERT(kTest, report.is_signaled_by(os::kAbortSignal));
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[abort-of-libc]: the child of the oracle calls abort of the C library, whose end the end of the door must match")
#include <cstdlib>

namespace {

void abort_of_the_c_library() noexcept { std::abort(); }

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() {
    test_abort_ends_by_the_signal_with_the_core_flag();
    test_handler_runs_first();
    test_handler_that_does_not_return();
    test_ignored_signal();
    test_blocked_signal();
    ::fixy::check::pass(kTest, "test_os_abort_door: all cases passed\n");
    return 0;
}
