// A fatal signal that comes while install_fatal_handlers of fixy/os/Signal.h puts its handlers on.
//
// The program links with a wrapper of the raw door that exchanges the action of a signal.  The wrapper sends SIGABRT to
// its thread directly after the exchange that puts the handler of the base on SIGABRT.  So the handler runs before the
// install goes on, which is the earliest moment of a signal.  Each case runs in a child of the child door.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/Signal.h>
#include <fixy/os/SignalTesting.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Abort.h>
#include <foundation/os/SignalDoor.h>

#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;

// The context of the test, and the context of the install.
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
[[nodiscard]] constexpr ::fixy::ColdInitCtx grant_startup() noexcept {
    return ::fixy::ColdInitCtx{eff::testing::init()};
}

// The exit code of a child whose own handler of SIGABRT ran.
constexpr std::uint8_t kOwnHandlerCode = 42;

// True from the start of the install to the signal of the wrapper.
constinit ::foundation::core::Atomic<bool> g_awaits_install{false};

// Sends SIGABRT to the calling thread.
void send_abort() noexcept {
    static_cast<void>(
        os::send_signal_to_calling_thread(::fixy::signal::mint_test_signal_key(kTest), os::SignalNumber::abort));
}

// Sends the signal of the test after the first exchange of the action of SIGABRT in the install.  Gives the word of
// that exchange back.
[[nodiscard]] long send_abort_after_the_exchange(long word, os::SignalNumber number) noexcept {
    if (number == os::SignalNumber::abort && g_awaits_install.exchange_acq_rel(false)) send_abort();
    return word;
}

// The own handler of the program: it ends the child with its code.
void end_with_the_own_code(os::SignalNumber /*number*/, os::SignalInfo const& /*info*/,
                           os::SignalContext& /*context*/) noexcept {
    fp::exit_now(kTest, kOwnHandlerCode);
}

// The report of the fatal handler, which writes nothing.
void report_nothing(int /*signal_number*/) noexcept {}

// Puts action on SIGABRT in a child, installs the fatal handlers, sends one more SIGABRT, and gives the end of the
// child.  The child ends with the code 0 when no signal ended it.
[[nodiscard]] fp::ChildReport install_over(os::KernelSignalAction const& action) {
    fp::Child child = fp::spawn_child(kTest, [&action]() noexcept {
                          static_cast<void>(os::exchange_signal_action(::fixy::signal::mint_test_signal_key(kTest),
                                                                       os::SignalNumber::abort, action)
                                                .expect("the kernel takes the action of the test"));
                          g_awaits_install.store_release(true);
                          ::fixy::signal::install_fatal_handlers(grant_startup(), &report_nothing)
                              .expect("the install of the handlers");
                          g_awaits_install.store_release(false);
                          send_abort();
                      }).expect("the test starts a child");
    return fp::wait(std::move(child)).expect("the test waits for its child");
}

// The handler of the base gives the signal on to the handler that the program had.
void test_a_signal_during_the_install_reaches_the_own_handler() {
    fp::ChildReport const report =
        install_over(os::signal_action_of(&end_with_the_own_code, 0, os::SignalMask::empty()));
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(kOwnHandlerCode));
}

// A signal that the program ignores ends nothing, during the install and after it.
void test_an_ignored_signal_stays_ignored() {
    fp::ChildReport const report = install_over(os::ignored_signal_action());
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
}

// A program with the default action ends by the signal.
void test_the_default_action_ends_the_process() {
    fp::ChildReport const report = install_over(os::default_signal_action());
    CRUCIBLE_TEST_ASSERT(kTest, report.is_signaled_by(os::kAbortSignal));
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[linker-wrap-signal-action]: the linker wrap of the door of a signal action sends a signal after the exchange")
extern "C" {
long __real__ZN10foundation2os6detail23exchange_signal_action_ENS0_9SignalKeyENS0_12SignalNumberERKNS0_18KernelSignalActionERS4_(
    os::SignalKey key, os::SignalNumber number, os::KernelSignalAction const& next,
    os::KernelSignalAction& previous) noexcept;
long __wrap__ZN10foundation2os6detail23exchange_signal_action_ENS0_9SignalKeyENS0_12SignalNumberERKNS0_18KernelSignalActionERS4_(
    os::SignalKey key, os::SignalNumber number, os::KernelSignalAction const& next,
    os::KernelSignalAction& previous) noexcept;

long __wrap__ZN10foundation2os6detail23exchange_signal_action_ENS0_9SignalKeyENS0_12SignalNumberERKNS0_18KernelSignalActionERS4_(
    os::SignalKey key, os::SignalNumber number, os::KernelSignalAction const& next,
    os::KernelSignalAction& previous) noexcept {
    return send_abort_after_the_exchange(
        __real__ZN10foundation2os6detail23exchange_signal_action_ENS0_9SignalKeyENS0_12SignalNumberERKNS0_18KernelSignalActionERS4_(
            key, number, next, previous),
        number);
}
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() {
    test_a_signal_during_the_install_reaches_the_own_handler();
    test_an_ignored_signal_stays_ignored();
    test_the_default_action_ends_the_process();
    ::fixy::check::pass(kTest, "test_os_signal_install: all tests passed\n");
    return 0;
}
