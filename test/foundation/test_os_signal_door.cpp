// Tests of the signal door of foundation/os/SignalDoor.h.
//
// The door part puts a handler on a signal, sends the signal to the calling
// thread, and the handler runs and returns: on x86_64 through the restorer of
// the base.  A blocked signal waits until the mask lets it in.  A handler with
// SA_ONSTACK runs on the alternate stack of the thread.  A send to a group of
// processes is refused, and a send to the own process arrives.
//
// The oracle part compares the words of foundation/os/SignalWords.h with
// <signal.h> of the C library.  It reads the bytes of the restorer, and it
// walks the frames from a handler with the unwinder of libgcc, which steps
// through the frame of the signal only by those bytes.  It also puts an
// action through sigaction of the C library, reads it and puts it back
// through the door, and the C library then reads its own action, and its
// handler runs and returns.  It probes the interceptors of the routes of a
// build with ThreadSanitizer: the kernel holds the handler of the sanitizer in
// place of the handler of the C library, and raise and kill of the own
// process deliver the signal before they return.  The door tests then run
// through those routes in that build.  Each test puts back each action, mask
// and stack that it changed.

#include <foundation/os/SignalDoor.h>

#include <fixy/Ctx.h>
#include <fixy/os/Process.h>
#include <fixy/os/SignalTesting.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Report.h>
#include <foundation/core/Scalar.h>
#include <foundation/os/GuardedRegion.h>

#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

// The count of the signals that the handler of the door took, and whether its
// last run was on the alternate stack of the thread.
constinit core::Atomic<std::uint32_t> g_handled{std::uint32_t{0}};
constinit core::Atomic<bool> g_was_on_alternate_stack{false};

// The key of the door, for the test.
[[nodiscard]] os::SignalKey test_key() noexcept {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    return ::fixy::signal::mint_test_signal_key(test);
}

// The handler of the door: it counts the signal, and it reads through the door
// whether it runs on the alternate stack.
void count_signal(os::SignalNumber /*number*/, os::SignalInfo const& /*info*/,
                  os::SignalContext& /*context*/) noexcept {
    static_cast<void>(g_handled.fetch_add_acq_rel(1));
    bool const is_on_stack =
        os::read_alternate_stack(test_key())
            .match([](os::KernelSignalStack stack) noexcept { return os::is_on_alternate_stack(stack); },
                   [](os::Errno) noexcept { return false; });
    g_was_on_alternate_stack.store_release(is_on_stack);
}

// Whether two actions are the same action.  In a build with ThreadSanitizer,
// the route puts each action through the C library, which gives each one
// SA_RESTORER and its own restorer, also the default action.  The interceptor
// of the sanitizer also gives the kernel a full mask for the default and the
// ignored action.  The kernel uses the mask only while a handler runs, so
// neither the restorer nor the mask of an action with no handler is a part of
// the action there.
[[nodiscard]] bool is_same_action(os::KernelSignalAction const& left, os::KernelSignalAction const& right) noexcept {
#if defined(__SANITIZE_THREAD__)
    std::uint64_t const flags = ~os::kSignalRestorerFlag;
    bool const has_handler = !os::is_default_action(left) && !os::is_ignored_action(left);
    return left.handler == right.handler && (left.flags & flags) == (right.flags & flags)
        && (!has_handler || left.mask == right.mask);
#else
    return left.handler == right.handler && left.flags == right.flags && left.restorer == right.restorer
        && left.mask == right.mask;
#endif
}

// Puts ACTION on NUMBER, and gives the action before it.
[[nodiscard]] os::KernelSignalAction put_action(os::SignalNumber number,
                                                os::KernelSignalAction const& action) noexcept {
    return os::exchange_signal_action(test_key(), number, action).expect("the kernel takes the action of the test");
}

// A handler runs on the send to the calling thread and returns.  On x86_64
// the kernel holds the action with SA_RESTORER and the restorer of the base,
// and on aarch64 with neither.  In a build with ThreadSanitizer, the read of
// the route gives the action as the door put it, with neither.  The previous
// action comes back as it was.
void test_handler_runs_and_returns() {
    os::KernelSignalAction const counted = os::signal_action_of(&count_signal, 0, os::SignalMask::empty());
    os::KernelSignalAction const previous = put_action(os::SignalNumber::user_one, counted);
    std::uint32_t const before = g_handled.load_acquire();
    CRUCIBLE_FATAL_INVARIANT(os::send_signal_to_calling_thread(test_key(), os::SignalNumber::user_one).is_ok());
    CRUCIBLE_FATAL_INVARIANT(g_handled.load_acquire() == before + 1);
    os::KernelSignalAction const held =
        os::read_signal_action(test_key(), os::SignalNumber::user_one).expect("the kernel reads the action");
    CRUCIBLE_FATAL_INVARIANT(held.handler == counted.handler);
    CRUCIBLE_FATAL_INVARIANT((held.flags & os::word_of(os::SignalFlag::info)) != 0);
#if defined(__x86_64__) && !defined(__SANITIZE_THREAD__)
    CRUCIBLE_FATAL_INVARIANT((held.flags & os::kSignalRestorerFlag) != 0);
    CRUCIBLE_FATAL_INVARIANT(held.restorer == os::signal_restorer_address());
#else
    CRUCIBLE_FATAL_INVARIANT((held.flags & os::kSignalRestorerFlag) == 0);
    CRUCIBLE_FATAL_INVARIANT(held.restorer == 0);
#endif
    os::KernelSignalAction const taken = put_action(os::SignalNumber::user_one, previous);
    CRUCIBLE_FATAL_INVARIANT(taken.handler == counted.handler);
    os::KernelSignalAction const restored =
        os::read_signal_action(test_key(), os::SignalNumber::user_one).expect("the kernel reads the action");
    CRUCIBLE_FATAL_INVARIANT(is_same_action(restored, previous));
}

// A blocked signal waits, and it arrives when the mask lets it in, before the
// change of the mask returns.
void test_mask_holds_a_signal() {
    os::KernelSignalAction const previous =
        put_action(os::SignalNumber::user_one, os::signal_action_of(&count_signal, 0, os::SignalMask::empty()));
    os::SignalMask const one = os::SignalMask::of(os::SignalNumber::user_one);
    os::SignalMask const before_mask =
        os::change_signal_mask(test_key(), os::SignalMaskChange::block, one).expect("the kernel blocks the signal");
    CRUCIBLE_FATAL_INVARIANT(!before_mask.has(os::SignalNumber::user_one));
    std::uint32_t const before = g_handled.load_acquire();
    CRUCIBLE_FATAL_INVARIANT(os::send_signal_to_calling_thread(test_key(), os::SignalNumber::user_one).is_ok());
    CRUCIBLE_FATAL_INVARIANT(g_handled.load_acquire() == before);
    os::SignalMask const blocked =
        os::change_signal_mask(test_key(), os::SignalMaskChange::unblock, one).expect("the kernel unblocks it");
    CRUCIBLE_FATAL_INVARIANT(blocked.has(os::SignalNumber::user_one));
#if defined(__SANITIZE_THREAD__)
    // The unblock is raw, so the handler of the sanitizer can keep the signal
    // pending until the next call that the sanitizer intercepts, such as the
    // read of the route of sigaction below.
    if (g_handled.load_acquire() == before) {
        static_cast<void>(os::read_signal_action(test_key(), os::SignalNumber::user_one));
    }
#endif
    CRUCIBLE_FATAL_INVARIANT(g_handled.load_acquire() == before + 1);
    CRUCIBLE_FATAL_INVARIANT(os::change_signal_mask(test_key(), os::SignalMaskChange::replace, before_mask).is_ok());
    static_cast<void>(put_action(os::SignalNumber::user_one, previous));
}

// A handler with SA_ONSTACK runs on the alternate stack of the thread, and
// the stack before it comes back.
void test_handler_runs_on_the_alternate_stack() {
    constexpr std::size_t kStackBytes = std::size_t{64} * 1024;
    os::GuardedRegion region =
        os::map_guarded_region(core::ByteCount{kStackBytes}).expect("the kernel maps the alternate stack");
    os::KernelSignalStack const next = os::alternate_stack_of(region);
    os::KernelSignalStack const previous_stack =
        os::exchange_alternate_stack(test_key(), next).expect("the kernel takes the alternate stack");
    os::KernelSignalStack const held = os::read_alternate_stack(test_key()).expect("the kernel reads the stack");
    CRUCIBLE_FATAL_INVARIANT(held.first == next.first && held.bytes == next.bytes);
    CRUCIBLE_FATAL_INVARIANT(!os::is_on_alternate_stack(held));
    os::KernelSignalAction const previous =
        put_action(os::SignalNumber::user_one,
                   os::signal_action_of(&count_signal, os::word_of(os::SignalFlag::on_stack), os::SignalMask::empty()));
    g_was_on_alternate_stack.store_release(false);
    CRUCIBLE_FATAL_INVARIANT(os::send_signal_to_calling_thread(test_key(), os::SignalNumber::user_one).is_ok());
    CRUCIBLE_FATAL_INVARIANT(g_was_on_alternate_stack.load_acquire());
    static_cast<void>(put_action(os::SignalNumber::user_one, previous));
    CRUCIBLE_FATAL_INVARIANT(os::exchange_alternate_stack(test_key(), previous_stack).is_ok());
}

// A send to the process group or to each process is refused with no call, and
// a send to the own process arrives.
void test_send_reaches_one_process() {
    CRUCIBLE_FATAL_INVARIANT(
        os::send_signal_to_process(test_key(), 0, os::SignalNumber::user_one).err().value_or(os::Errno::eio)
        == os::Errno::einval);
    CRUCIBLE_FATAL_INVARIANT(
        os::send_signal_to_process(test_key(), -1, os::SignalNumber::user_one).err().value_or(os::Errno::eio)
        == os::Errno::einval);
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto const self = core::bit_cast<std::int32_t>(static_cast<std::uint32_t>(::fixy::process::current_process(test)));
    os::KernelSignalAction const previous =
        put_action(os::SignalNumber::user_one, os::signal_action_of(&count_signal, 0, os::SignalMask::empty()));
    std::uint32_t const before = g_handled.load_acquire();
    CRUCIBLE_FATAL_INVARIANT(os::send_signal_to_process(test_key(), self, os::SignalNumber::user_one).is_ok());
    CRUCIBLE_FATAL_INVARIANT(g_handled.load_acquire() == before + 1);
    static_cast<void>(put_action(os::SignalNumber::user_one, previous));
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[signal-calls-of-libc]: the test compares the words of the door with <signal.h>, puts an action through sigaction of the C library, and walks the frames of a handler with the unwinder of libgcc")
#include <signal.h>
#include <unwind.h>

#include <cstring>

namespace {

static_assert(static_cast<int>(os::SignalNumber::illegal_instruction) == SIGILL);
static_assert(static_cast<int>(os::SignalNumber::breakpoint_trap) == SIGTRAP);
static_assert(static_cast<int>(os::SignalNumber::abort) == SIGABRT);
static_assert(static_cast<int>(os::SignalNumber::bus_error) == SIGBUS);
static_assert(static_cast<int>(os::SignalNumber::floating_point) == SIGFPE);
static_assert(static_cast<int>(os::SignalNumber::kill) == SIGKILL);
static_assert(static_cast<int>(os::SignalNumber::user_one) == SIGUSR1);
static_assert(static_cast<int>(os::SignalNumber::segmentation_fault) == SIGSEGV);
static_assert(static_cast<int>(os::SignalNumber::user_two) == SIGUSR2);
static_assert(static_cast<int>(os::SignalNumber::stop) == SIGSTOP);
static_assert(static_cast<int>(os::SignalNumber::terminal_stop) == SIGTSTP);
static_assert(static_cast<int>(os::SignalNumber::terminal_input) == SIGTTIN);
static_assert(static_cast<int>(os::SignalNumber::terminal_output) == SIGTTOU);
static_assert(static_cast<int>(os::SignalNumber::bad_system_call) == SIGSYS);
static_assert(os::word_of(os::SignalFlag::info) == SA_SIGINFO);
static_assert(os::word_of(os::SignalFlag::on_stack) == SA_ONSTACK);
static_assert(os::word_of(os::SignalFlag::restart) == SA_RESTART);
static_assert(os::word_of(os::SignalFlag::no_defer) == SA_NODEFER);
static_assert(os::word_of(os::SignalFlag::reset_handler) == SA_RESETHAND);
static_assert(os::kSignalStackInUse == SS_ONSTACK);
static_assert(os::kSignalStackDisabled == SS_DISABLE);
static_assert(static_cast<int>(os::SignalMaskChange::block) == SIG_BLOCK);
static_assert(static_cast<int>(os::SignalMaskChange::unblock) == SIG_UNBLOCK);
static_assert(static_cast<int>(os::SignalMaskChange::replace) == SIG_SETMASK);

// The handler words of the default action and of an ignored signal are the
// words of SIG_DFL and SIG_IGN.
void test_handler_words_agree_with_the_c_library() {
    CRUCIBLE_FATAL_INVARIANT(os::kDefaultSignalHandler == __builtin_bit_cast(std::uint64_t, SIG_DFL));
    CRUCIBLE_FATAL_INVARIANT(os::kIgnoredSignalHandler == __builtin_bit_cast(std::uint64_t, SIG_IGN));
}

// The restorer holds the bytes that the unwinder of libgcc and gdb look for:
// mov $15, %rax and syscall.
void test_restorer_holds_the_bytes_of_the_unwinder() {
#if defined(__x86_64__)
    unsigned char const expected[] = {0x48, 0xc7, 0xc0, 0x0f, 0x00, 0x00, 0x00, 0x0f, 0x05};
    unsigned char held[sizeof expected] = {};
    std::memcpy(held, __builtin_bit_cast(void const*, os::signal_restorer_address()), sizeof held);
    CRUCIBLE_FATAL_INVARIANT(std::memcmp(held, expected, sizeof held) == 0);
#else
    CRUCIBLE_FATAL_INVARIANT(os::signal_restorer_address() == 0);
#endif
}

// The frames of the walk of the unwinder that runs.  Two walks never overlap:
// the walk of the send ends before the send, and the walk of the handler runs
// after it.
volatile sig_atomic_t g_walked_frames = 0;

_Unwind_Reason_Code count_frame(_Unwind_Context* /*context*/, void* /*argument*/) {
    g_walked_frames = g_walked_frames + 1;
    return _URC_NO_REASON;
}

// The frames of a walk of the unwinder from the call.
[[gnu::noinline]] int count_frames_here() {
    g_walked_frames = 0;
    _Unwind_Backtrace(&count_frame, nullptr);
    return g_walked_frames;
}

// The frames of the walk of the last run of the handler.
volatile sig_atomic_t g_handler_frames = 0;

void count_handler_frames(os::SignalNumber /*number*/, os::SignalInfo const& /*info*/,
                          os::SignalContext& /*context*/) noexcept {
    g_handler_frames = count_frames_here();
}

[[gnu::noinline]] int send_and_count_frames() {
    int const here = count_frames_here();
    CRUCIBLE_FATAL_INVARIANT(os::send_signal_to_calling_thread(test_key(), os::SignalNumber::user_two).is_ok());
    return here;
}

// The walk from the handler passes through the frame of the signal to the
// frames of the send, so it holds more frames than a walk from the send.  A
// walk that stops at the frame of the signal holds the handler and the walk
// only, which is fewer.
void test_backtrace_steps_through_the_frame() {
    os::KernelSignalAction const previous =
        put_action(os::SignalNumber::user_two, os::signal_action_of(&count_handler_frames, 0, os::SignalMask::empty()));
    int const at_send = send_and_count_frames();
    CRUCIBLE_FATAL_INVARIANT(g_handler_frames > at_send);
    static_cast<void>(put_action(os::SignalNumber::user_two, previous));
}

// The count of the handler of the C library.
volatile sig_atomic_t g_libc_handled = 0;

void count_libc_signal(int /*number*/, siginfo_t* /*info*/, void* /*context*/) { g_libc_handled = g_libc_handled + 1; }

// The C library puts its action with its own restorer.  The door reads it,
// replaces it and puts it back as it was, and the C library then reads its
// own action, and its handler runs and returns.
void test_action_of_the_c_library_comes_back() {
    struct sigaction installed{};
    installed.sa_sigaction = &count_libc_signal;
    installed.sa_flags = SA_SIGINFO;
    struct sigaction before{};
    CRUCIBLE_FATAL_INVARIANT(sigaction(SIGUSR2, &installed, &before) == 0);
    os::KernelSignalAction const of_library =
        os::read_signal_action(test_key(), os::SignalNumber::user_two).expect("the kernel reads the action");
    os::KernelSignalAction const in_kernel =
        os::read_kernel_signal_action(test_key(), os::SignalNumber::user_two).expect("the kernel reads the action");
#if defined(__SANITIZE_THREAD__)
    // The probe of the interceptor of sigaction: the sanitizer gives the
    // kernel its own handler, which defers the signal to a safe point of the
    // runtime and then calls the handler of the test.  The route of the door
    // reads the action as the C library put it.
    CRUCIBLE_FATAL_INVARIANT(in_kernel.handler != of_library.handler);
#else
    CRUCIBLE_FATAL_INVARIANT(in_kernel.handler == of_library.handler);
#endif
    CRUCIBLE_FATAL_INVARIANT(of_library.handler == __builtin_bit_cast(std::uint64_t, &count_libc_signal));
    CRUCIBLE_FATAL_INVARIANT((of_library.flags & SA_SIGINFO) != 0);
#if defined(__x86_64__) && !defined(__SANITIZE_THREAD__)
    CRUCIBLE_FATAL_INVARIANT((of_library.flags & os::kSignalRestorerFlag) != 0);
    CRUCIBLE_FATAL_INVARIANT(of_library.restorer != 0 && of_library.restorer != os::signal_restorer_address());
#endif
    os::KernelSignalAction const taken =
        put_action(os::SignalNumber::user_two, os::signal_action_of(&count_signal, 0, os::SignalMask::empty()));
    CRUCIBLE_FATAL_INVARIANT(taken.handler == of_library.handler && taken.flags == of_library.flags);
    CRUCIBLE_FATAL_INVARIANT(taken.restorer == of_library.restorer && taken.mask == of_library.mask);
    static_cast<void>(put_action(os::SignalNumber::user_two, taken));
    struct sigaction again{};
    CRUCIBLE_FATAL_INVARIANT(sigaction(SIGUSR2, nullptr, &again) == 0);
    CRUCIBLE_FATAL_INVARIANT(again.sa_sigaction == &count_libc_signal && (again.sa_flags & SA_SIGINFO) != 0);
    sig_atomic_t const counted = g_libc_handled;
    // The send of the door delivers the signal before it returns: through the
    // raw tgkill, or through the route of raise in a build with
    // ThreadSanitizer.
    CRUCIBLE_FATAL_INVARIANT(os::send_signal_to_calling_thread(test_key(), os::SignalNumber::user_two).is_ok());
    CRUCIBLE_FATAL_INVARIANT(g_libc_handled == counted + 1);
    // The probes of the interceptors of raise and of kill: the sanitizer
    // delivers a signal of the own process before each call returns, so the
    // routes of a send of the door can go through the two calls.  In each
    // other build, the kernel delivers the signal before each call returns.
    CRUCIBLE_FATAL_INVARIANT(raise(SIGUSR2) == 0);
    CRUCIBLE_FATAL_INVARIANT(g_libc_handled == counted + 2);
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto const self = core::bit_cast<std::int32_t>(static_cast<std::uint32_t>(::fixy::process::current_process(test)));
    CRUCIBLE_FATAL_INVARIANT(kill(self, SIGUSR2) == 0);
    CRUCIBLE_FATAL_INVARIANT(g_libc_handled == counted + 3);
    CRUCIBLE_FATAL_INVARIANT(sigaction(SIGUSR2, &before, nullptr) == 0);
}

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The probes of the interceptors run first, so a missing interceptor fails at
// its probe before a route of the door runs.
int main() {
    test_handler_words_agree_with_the_c_library();
    test_restorer_holds_the_bytes_of_the_unwinder();
    test_action_of_the_c_library_comes_back();
    test_handler_runs_and_returns();
    test_mask_holds_a_signal();
    test_handler_runs_on_the_alternate_stack();
    test_send_reaches_one_process();
    test_backtrace_steps_through_the_frame();
    return 0;
}
