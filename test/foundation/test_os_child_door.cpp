// Tests of the wait and the exit of the child door of
// foundation/os/ChildProcess.h.  Each case runs in a child of the child door
// of fixy/os/Process.h.
//
// The door part:
//   - A handler of the parent ends a child that waits in a stop, and the wait
//     of the door gives the end by SIGKILL.  A wait with no option reports no
//     stop of a child with no tracer, so only the handler ends the wait.
//   - The exit of the door gives its code.  It is a raw exit_group, which
//     flushes no stream of the C library, so a text that the child buffered
//     in stderr is lost.  In a build with ThreadSanitizer, the exit goes
//     through _exit of the C library, whose interceptor flushes stdout and
//     stderr, so the text comes out there.
//
// The oracle part compares the decode of the door with the macros of
// <sys/wait.h> for each status word of 16 bits.  It also probes the
// interceptors of the two routes of a build with ThreadSanitizer (the
// sanitizers of foundation/os/Syscall.h), before the door runs through them:
//   - wait4 of the C library runs the handler while the wait blocks, or at
//     the start of the wait when the signal came first.  The sanitizer holds
//     a signal that comes outside a call that it intercepts, so a raw wait4
//     ends with eintr before the handler runs, or it never ends.
//   - _exit of the C library flushes the text that the child buffered only
//     in a build with ThreadSanitizer.
// Each test puts back each action and mask that it changed.

#include <foundation/os/ChildProcess.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/SignalTesting.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Scalar.h>
#include <foundation/os/SignalDoor.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The exit code of a child that ends through the exit of the door.
constexpr std::uint8_t kExitCode = 42;

// The signal of the parent that ends the waited child, and the signal that
// ends it.
constexpr os::SignalNumber kWakeSignal = os::SignalNumber::user_one;
constexpr std::uint8_t kKillSignal = static_cast<std::uint8_t>(os::SignalNumber::kill);

// The waited child, which the handler of the parent ends, and the count of
// the runs of the handler.
constinit core::Atomic<std::int32_t> g_waited_child{std::int32_t{0}};
constinit core::Atomic<std::uint32_t> g_handled{std::uint32_t{0}};

[[nodiscard]] os::SignalKey test_key() noexcept { return ::fixy::signal::mint_test_signal_key(kTest); }

// The id of a process as the signal door takes it.
[[nodiscard]] std::int32_t process_word(fp::ProcessId process) noexcept {
    return core::bit_cast<std::int32_t>(static_cast<std::uint32_t>(process));
}

// Puts ACTION on the wake signal, and gives the action before it.
[[nodiscard]] os::KernelSignalAction put_wake_action(os::KernelSignalAction const& action) noexcept {
    return os::exchange_signal_action(test_key(), kWakeSignal, action)
        .expect("the kernel takes the action of the test");
}

// The handler of the wake signal in the parent: it ends the waited child
// with SIGKILL.  The action has no SA_RESTART, so a wait that the signal
// interrupts ends with eintr.
void end_waited_child(os::SignalNumber /*number*/, os::SignalInfo const& /*info*/,
                      os::SignalContext& /*context*/) noexcept {
    static_cast<void>(g_handled.fetch_add_acq_rel(1));
    static_cast<void>(os::send_signal_to_process(test_key(), g_waited_child.load_acquire(), os::SignalNumber::kill));
}

// Starts the waited child: it sends the wake signal to the parent and stops.
// The parent blocks the wake signal until it holds the id of the child, so
// the handler always finds the child.
[[nodiscard]] fp::Child start_waited_child() {
    os::SignalMask const wake = os::SignalMask::of(kWakeSignal);
    std::int32_t const parent = process_word(fp::current_process(kTest));
    CRUCIBLE_TEST_ASSERT(kTest, os::change_signal_mask(test_key(), os::SignalMaskChange::block, wake).is_ok());
    fp::Child child = fp::spawn_child(kTest, [parent] noexcept {
                          static_cast<void>(os::send_signal_to_process(test_key(), parent, kWakeSignal));
                          static_cast<void>(os::send_signal_to_calling_thread(test_key(), os::SignalNumber::stop));
                      }).expect("the test starts a child");
    g_waited_child.store_release(process_word(child.id()));
    CRUCIBLE_TEST_ASSERT(kTest, os::change_signal_mask(test_key(), os::SignalMaskChange::unblock, wake).is_ok());
    return child;
}

// Starts a child that runs BODY, and gives its report after its end.
template <class Body>
[[nodiscard]] fp::ChildReport run_child(Body&& body) {
    fp::Child child = fp::spawn_child(kTest, std::forward<Body>(body)).expect("the test starts a child");
    return fp::wait(std::move(child)).expect("the test waits for its child");
}

void buffer_text_in_standard_error() noexcept;
[[nodiscard]] ::fixy::TextView buffered_text() noexcept;

// True in a build with ThreadSanitizer, whose interceptor of _exit flushes
// stdout and stderr.
#if defined(__SANITIZE_THREAD__)
constexpr bool kExitFlushesStreams = true;
#else
constexpr bool kExitFlushesStreams = false;
#endif

// The output of a child that buffered the text in stderr and then ended
// through _exit or through the exit of the door: the text only in a build
// with ThreadSanitizer.
[[nodiscard]] ::fixy::TextView output_after_exit() noexcept {
    return kExitFlushesStreams ? buffered_text() : ::fixy::TextView{};
}

// The wait of the door ends when the handler of the parent ends the child.
// In a build with ThreadSanitizer, the wait goes through the route of wait4.
void test_wait_of_the_door_runs_the_handler() {
    os::KernelSignalAction const previous =
        put_wake_action(os::signal_action_of(&end_waited_child, 0, os::SignalMask::empty()));
    std::uint32_t const before = g_handled.load_acquire();
    fp::ChildReport const report = fp::wait(start_waited_child()).expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_signaled_by(kKillSignal));
    CRUCIBLE_TEST_ASSERT(kTest, g_handled.load_acquire() == before + 1);
    static_cast<void>(put_wake_action(previous));
}

// The exit of the door gives its code, and the output of _exit of the C
// library.
void test_exit_of_the_door() {
    fp::ChildReport const report = run_child([] noexcept {
        buffer_text_in_standard_error();
        fp::exit_now(kTest, kExitCode);
    });
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(kExitCode));
    CRUCIBLE_TEST_ASSERT(kTest, report.output() == output_after_exit());
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[wait-and-exit-of-libc]: the oracle decodes each status word with <sys/wait.h>, and probes wait4 and _exit of the C library, whose interceptors the routes of the door take")
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <sys/wait.h>
#include <unistd.h>

namespace {

// The text that a child buffers in stderr, and the buffer of the stream.
constexpr char kBufferedLine[] = "a text in the buffer of stderr\n";
char g_error_buffer[4096]{};

// Gives stderr a full buffer, and writes the text into it with no flush.
void buffer_text_in_standard_error() noexcept {
    CRUCIBLE_FATAL_INVARIANT(std::setvbuf(stderr, g_error_buffer, _IOFBF, sizeof g_error_buffer) == 0);
    CRUCIBLE_FATAL_INVARIANT(std::fputs(kBufferedLine, stderr) >= 0);
}

::fixy::TextView buffered_text() noexcept { return ::fixy::TextView{kBufferedLine}; }

// The decode of the door agrees with WIFSIGNALED, WTERMSIG, WCOREDUMP and
// WEXITSTATUS for each word of 16 bits, also with bits above them, which the
// kernel does not write.  Complexity: linear in the 2^18 words.
void test_decode_agrees_with_the_c_library() {
    for (std::uint32_t const high : {0x00000000u, 0x00010000u, 0x7fff0000u, 0x80000000u}) {
        for (std::uint32_t low = 0; low <= 0xffff; ++low) {
            int const word = core::bit_cast<int>(high | low);
            os::ChildEnd const end = os::decode_child_end(word);
            if (WIFSIGNALED(word)) {
                CRUCIBLE_TEST_ASSERT(kTest, end.kind == os::ChildEndKind::signaled);
                CRUCIBLE_TEST_ASSERT(kTest, end.number == WTERMSIG(word));
                CRUCIBLE_TEST_ASSERT(kTest, end.has_core_dump == (WCOREDUMP(word) != 0));
            } else {
                CRUCIBLE_TEST_ASSERT(kTest, end.kind == os::ChildEndKind::exited);
                CRUCIBLE_TEST_ASSERT(kTest, end.number == WEXITSTATUS(word));
                CRUCIBLE_TEST_ASSERT(kTest, !end.has_core_dump);
            }
        }
    }
}

// Waits for CHILD through wait4 of the C library, again after an eintr, and
// gives the status word.  The handler ran before each eintr.
[[nodiscard]] int wait_of_the_c_library(std::int32_t child, std::uint32_t handled_before) noexcept {
    int word = 0;
    while (::wait4(child, &word, 0, nullptr) < 0) {
        CRUCIBLE_FATAL_INVARIANT(errno == EINTR);
        CRUCIBLE_FATAL_INVARIANT(g_handled.load_acquire() > handled_before);
    }
    return word;
}

// The probe of the interceptor of wait4: the handler of the parent runs while
// the wait of the C library blocks, or at its start, and the wait gives the
// end by SIGKILL.  The C library reaps the child, so the wait of the door
// then finds no child.
void test_wait_of_the_c_library_runs_the_handler() {
    os::KernelSignalAction const previous =
        put_wake_action(os::signal_action_of(&end_waited_child, 0, os::SignalMask::empty()));
    std::uint32_t const before = g_handled.load_acquire();
    fp::Child child = start_waited_child();
    int const word = wait_of_the_c_library(process_word(child.id()), before);
    CRUCIBLE_TEST_ASSERT(kTest, WIFSIGNALED(word) && WTERMSIG(word) == SIGKILL);
    CRUCIBLE_TEST_ASSERT(kTest, g_handled.load_acquire() == before + 1);
    CRUCIBLE_TEST_ASSERT(kTest, fp::wait(std::move(child)).err().value_or(os::Errno::eio) == os::Errno::echild);
    static_cast<void>(put_wake_action(previous));
}

// The probe of the interceptor of _exit: the interceptor of ThreadSanitizer
// flushes stdout and stderr as the last of its exit steps.  The _exit of the
// C library in each other build flushes no stream.
void test_exit_of_the_c_library() {
    fp::ChildReport const report = run_child([] noexcept {
        buffer_text_in_standard_error();
        ::_exit(kExitCode);
    });
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(kExitCode));
    CRUCIBLE_TEST_ASSERT(kTest, report.output() == output_after_exit());
}

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The probes of the interceptors run first, so a missing interceptor fails at
// its probe before a route of the door runs.
int main() {
    test_decode_agrees_with_the_c_library();
    test_wait_of_the_c_library_runs_the_handler();
    test_wait_of_the_door_runs_the_handler();
    test_exit_of_the_c_library();
    test_exit_of_the_door();
    ::fixy::check::pass(kTest, "test_os_child_door: all cases passed\n");
    return 0;
}
