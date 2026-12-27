#pragma once

// The words of the raw signal calls of the base, and their floor functions:
// rt_sigaction, rt_sigprocmask, sigaltstack, tgkill and kill, and the
// exit_group of the abort door of foundation/os/Abort.h.  The signal door of
// foundation/os/SignalDoor.h gives each signal call a Result.
//
// One home
//   The bodies of the floor functions are in src/foundation/os/Syscall.cpp,
//   beside the primitive.  They issue each call with its number and with no
//   enumerator of Syscall, as the block of SIGPIPE does.  So the deny rows of
//   the signal calls and of the exits in utils/rule-table.txt still refuse
//   each such raw call in each other file.  That file is the one stated
//   exception of each row.
//
// The key
//   Each floor function takes a SignalKey.  Its constructor is private, and
//   each friend is a door class with one definition.  Rule R20 of
//   misc/01_10_2026_quarantine.md lets a door change a disposition only in a
//   call that takes an Init context, or in the handler of the door, and the
//   key keeps each other caller from the calls.  SignalTestDoor of
//   fixy/os/SignalTesting.h makes a key only for a context that owns Test.
//
// The records of the kernel
//   rt_sigaction takes the record of the kernel, and not the struct sigaction
//   of the C library: the handler, the flags, the restorer, and the mask of
//   the 64 signals in one word.  The kernel refuses a mask of a size other
//   than 8 bytes with EINVAL.  sigaltstack takes the stack_t of the kernel:
//   the first byte, the flags and the size.  Each record has the same layout
//   on x86_64 and on aarch64, and each signal number below is the same on the
//   two architectures.  test/foundation/test_os_signal_door.cpp compares each
//   word with <signal.h> of the C library, because src/foundation/os/Syscall.cpp
//   cannot include <asm/signal.h> beside the headers of the C library.
//
// The restorer
//   On x86_64, the kernel builds the frame of a handler only for an action
//   with SA_RESTORER and a restorer, which issues rt_sigreturn when the
//   handler returns.  Without it, the kernel refuses the frame and forces
//   SIGSEGV.  So the floor function of rt_sigaction gives each action with a
//   handler and no SA_RESTORER the restorer of src/foundation/os/Syscall.cpp.
//   An action that names a restorer of its own keeps it, as an action that
//   the C library installed does.  The restorer holds the bytes
//   48 c7 c0 0f 00 00 00 0f 05 (mov $15, %rax and syscall) and no FDE, with a
//   nop of its own section before it.  The unwinder of libgcc and gdb find the
//   frame of a signal only by those bytes, and the unwinder looks up an FDE
//   one byte below the return address, so the nop keeps the FDE of another
//   function from that byte.  So a backtrace from a handler steps through the
//   frame.  On aarch64, the
//   kernel returns through the trampoline of the vDSO when SA_RESTORER is
//   clear, as the C library does there, so the floor function sets no
//   restorer.
//
// ThreadSanitizer
//   The runtime of the sanitizer gives the kernel its own handler for each
//   action that its interceptor of sigaction sees, and it calls the handler
//   of the action at a safe point of the runtime.  Its interceptors of raise
//   and of kill deliver a signal of the own process before each call returns.
//   A raw call breaks that model.  So in a build with ThreadSanitizer, the
//   floor functions of an action and of a send take the routes of
//   src/foundation/os/Intercepted.cpp through sigaction, raise and kill of
//   the C library.  The preset chooses the route at compile time, and no
//   other build compiles a route.  An action that the route puts holds the
//   restorer of the C library, and the read of the route gives the action as
//   the door put it.  The mask, the alternate stack and the raw read of the
//   kernel stay raw, because the sanitizer keeps no state of them.  The
//   sanitizer can keep a signal that a raw unblock of the mask lets in
//   pending until the next call that it intercepts.  test_os_signal_door
//   probes each interceptor of a route before the tests of the routes.
//
// This header is in the floor layer F0_os of utils/rule-table.txt.

#include <foundation/ByteSeal.h>

#include <cstdint>

namespace foundation::os {

// A signal of Linux that the base names, with the same number on x86_64 and
// on aarch64.
enum class SignalNumber : std::uint8_t {
    illegal_instruction = 4,
    breakpoint_trap = 5,
    abort = 6,
    bus_error = 7,
    floating_point = 8,
    kill = 9,
    user_one = 10,
    segmentation_fault = 11,
    user_two = 12,
    stop = 19,
    terminal_stop = 20,
    terminal_input = 21,
    terminal_output = 22,
    bad_system_call = 31,
};

// The word of a set of signals, as the kernel reads and writes it: the bit
// N - 1 for the signal N, in the mask of a thread and of an action.
enum class KernelSignalSet : std::uint64_t {
};

// A set of signals.  A mask carries no authority, because the SignalKey of a
// call does, so its constructor from the word of the kernel is public.  It is
// explicit, so no word becomes a mask by an implicit conversion.
class SignalMask final {
public:
    explicit constexpr SignalMask(KernelSignalSet set) noexcept : set_{set} {}

    [[nodiscard]] static constexpr SignalMask empty() noexcept { return SignalMask{KernelSignalSet{0}}; }
    [[nodiscard]] static constexpr SignalMask full() noexcept { return SignalMask{KernelSignalSet{~std::uint64_t{0}}}; }
    [[nodiscard]] static constexpr SignalMask of(SignalNumber number) noexcept {
        return SignalMask{KernelSignalSet{bit_of(number)}};
    }

    [[nodiscard]] constexpr SignalMask with(SignalNumber number) const noexcept {
        return SignalMask{KernelSignalSet{bits() | bit_of(number)}};
    }
    [[nodiscard]] constexpr bool has(SignalNumber number) const noexcept { return (bits() & bit_of(number)) != 0; }
    [[nodiscard]] constexpr KernelSignalSet set() const noexcept { return set_; }

    friend constexpr bool operator==(SignalMask, SignalMask) noexcept = default;

private:
    [[nodiscard]] static constexpr std::uint64_t bit_of(SignalNumber number) noexcept {
        return std::uint64_t{1} << (static_cast<std::uint8_t>(number) - 1U);
    }
    [[nodiscard]] constexpr std::uint64_t bits() const noexcept { return static_cast<std::uint64_t>(set_); }

    KernelSignalSet set_{};
};

// A flag of an action: the flags SA_SIGINFO, SA_ONSTACK, SA_RESTART,
// SA_NODEFER and SA_RESETHAND of the kernel.
enum class SignalFlag : std::uint64_t {
    info = 0x00000004,
    on_stack = 0x08000000,
    restart = 0x10000000,
    no_defer = 0x40000000,
    reset_handler = 0x80000000,
};

// The flag SA_RESTORER: the action names its restorer.  Only the floor
// function of rt_sigaction sets it, on x86_64.
inline constexpr std::uint64_t kSignalRestorerFlag = 0x04000000;

// The handler word of the default action (SIG_DFL), and of an ignored signal
// (SIG_IGN).
inline constexpr std::uint64_t kDefaultSignalHandler = 0;
inline constexpr std::uint64_t kIgnoredSignalHandler = 1;

// The siginfo_t of the kernel, as a handler gets it: 128 bytes, with the
// number, the error and the code first.
struct SignalInfo {
    std::int32_t number = 0;
    std::int32_t error = 0;
    std::int32_t code = 0;
    std::int32_t padding = 0;
    std::uint64_t fields[14]{};
};

// Whether a process sent the signal: the code SI_USER, SI_QUEUE, SI_TKILL or
// another code at or below zero.  A fault of the thread has a code above zero.
[[nodiscard]] constexpr bool is_sent_by_process(SignalInfo const& info) noexcept { return info.code <= 0; }

// The ucontext_t of the thread that a signal interrupted.  The base reads no
// field of it, so the type has no definition.
struct SignalContext;

// A handler of a signal, which the kernel calls with SA_SIGINFO: the number,
// the siginfo_t and the ucontext_t of the thread.  With SA_SIGINFO the kernel
// passes the two records in each call, so the handler takes references, which
// have the ABI of the pointers of the kernel on x86_64 and on aarch64.  The
// number can be a signal that SignalNumber does not name.
using SignalHandler = void (*)(SignalNumber number, SignalInfo const& info, SignalContext& context) noexcept;

// The record of an action of the kernel (struct sigaction of <asm/signal.h>):
// the handler word, the flags, the restorer and the mask that the handler
// blocks while it runs.
struct KernelSignalAction {
    std::uint64_t handler = kDefaultSignalHandler;
    std::uint64_t flags = 0;
    std::uint64_t restorer = 0;
    KernelSignalSet mask{};
};

// The default action, and the action of an ignored signal.
[[nodiscard]] constexpr KernelSignalAction default_signal_action() noexcept { return KernelSignalAction{}; }
[[nodiscard]] constexpr KernelSignalAction ignored_signal_action() noexcept {
    return KernelSignalAction{.handler = kIgnoredSignalHandler};
}

// The action that calls HANDLER with SA_SIGINFO and each flag of FLAGS, and
// blocks BLOCKED and the signal itself while the handler runs.
[[nodiscard]] inline KernelSignalAction signal_action_of(SignalHandler handler, std::uint64_t flags,
                                                         SignalMask blocked) noexcept {
    return KernelSignalAction{.handler = __builtin_bit_cast(std::uint64_t, handler),
                              .flags = flags | static_cast<std::uint64_t>(SignalFlag::info),
                              .mask = blocked.set()};
}

// The word of one flag of an action.
[[nodiscard]] constexpr std::uint64_t word_of(SignalFlag flag) noexcept { return static_cast<std::uint64_t>(flag); }

// Whether the action is the default action, or ignores the signal.  The
// kernel reads the handler word alone, with SA_SIGINFO or without it.
[[nodiscard]] constexpr bool is_default_action(KernelSignalAction const& action) noexcept {
    return action.handler == kDefaultSignalHandler;
}
[[nodiscard]] constexpr bool is_ignored_action(KernelSignalAction const& action) noexcept {
    return action.handler == kIgnoredSignalHandler;
}

// The record of an alternate stack of the kernel (stack_t of
// <asm/signal.h>): its first byte, its flags and its size.
struct KernelSignalStack {
    std::uint64_t first = 0;
    std::int32_t flags = 0;
    std::int32_t padding = 0;
    std::uint64_t bytes = 0;
};

// The flags of an alternate stack: the thread runs on it (SS_ONSTACK), and
// the thread has none (SS_DISABLE).
inline constexpr std::int32_t kSignalStackInUse = 1;
inline constexpr std::int32_t kSignalStackDisabled = 2;

// The change of the mask of the calling thread: SIG_BLOCK adds the set,
// SIG_UNBLOCK removes it, and SIG_SETMASK replaces the mask.
enum class SignalMaskChange : std::uint8_t {
    block = 0,
    unblock = 1,
    replace = 2,
};

// The door of a test to the key (fixy/os/SignalTesting.h).
class SignalTestDoor;

// The door of the signal door of fixy/os/Signal.h to the key, defined only in
// src/fixy/os/Signal.cpp: the handlers of the fatal signals, the alternate
// stack of a thread, the two signals of the child door and the child reset.
class FatalSignalDoor;

// The door of the abort door of foundation/os/Abort.h to the key, defined only
// in src/foundation/os/Abort.cpp.
class AbortSignalDoor;

// The key of the floor functions below.  The constructor is private, and each
// friend is a door class with one definition.
class [[nodiscard]] SignalKey final {
    friend class SignalTestDoor;
    friend class FatalSignalDoor;
    friend class AbortSignalDoor;

    constexpr SignalKey() noexcept = default;

    // A copy of bytes builds no key (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

namespace detail {

// The floor functions.  Each gives the word of the kernel: zero, or -E for
// the error E.  Their bodies are in src/foundation/os/Syscall.cpp.

// rt_sigaction: puts NEXT on the signal and writes the action before it into
// PREVIOUS (the restorer above).
[[nodiscard]] long exchange_signal_action_(SignalKey key, SignalNumber number, KernelSignalAction const& next,
                                           KernelSignalAction& previous) noexcept;

// rt_sigaction with no new action: writes the action of the signal into
// CURRENT.
[[nodiscard]] long read_signal_action_(SignalKey key, SignalNumber number, KernelSignalAction& current) noexcept;

// rt_sigaction with no new action, raw in each build: writes the action that
// the kernel holds for the signal into CURRENT.  A read changes no
// disposition.
[[nodiscard]] long read_kernel_signal_action_(SignalKey key, SignalNumber number, KernelSignalAction& current) noexcept;

// rt_sigprocmask of the calling thread: changes the mask by CHANGE with the
// set MASK, and writes the mask before it into PREVIOUS.
[[nodiscard]] long change_signal_mask_(SignalKey key, SignalMaskChange change, SignalMask mask,
                                       KernelSignalSet& previous) noexcept;

// sigaltstack: puts NEXT as the alternate stack of the calling thread, and
// writes the stack before it into PREVIOUS.
[[nodiscard]] long exchange_alternate_stack_(SignalKey key, KernelSignalStack const& next,
                                             KernelSignalStack& previous) noexcept;

// sigaltstack with no new stack: writes the alternate stack of the calling
// thread into CURRENT.
[[nodiscard]] long read_alternate_stack_(SignalKey key, KernelSignalStack& current) noexcept;

// tgkill to the calling thread, as raise of the C library sends it: each
// signal stays blocked from the read of the ids to the send, so a handler
// that runs between them cannot fork and send the signal to a child.  The
// signal arrives when the mask comes back, before the call returns.
[[nodiscard]] long send_signal_to_calling_thread_(SignalKey key, SignalNumber number) noexcept;

// kill of the process PROCESS.
[[nodiscard]] long send_signal_to_process_(SignalKey key, std::int32_t process, SignalNumber number) noexcept;

// The last step of the abort door: a trap instruction, ud2 on x86_64 and brk
// with the immediate 1000 on aarch64 as the C library has, and then
// exit_group with the exit code CODE.  exit_group ends each thread of the
// process with no exit hook, no static destructor and no flush of a stream,
// and it runs only when a handler of the trap returns past the instruction.
// The trap is inline assembly, so the compiler keeps the exit after it.  Only
// the abort door calls it, and the deny row of the exits in
// utils/rule-table.txt names this one home.
[[noreturn]] void trap_then_exit_process_group_(SignalKey key, std::uint8_t code) noexcept;

}  // namespace detail

// The address of the restorer on x86_64, for the test of its bytes, and zero
// on aarch64.
[[nodiscard]] std::uint64_t signal_restorer_address() noexcept;

}  // namespace foundation::os
