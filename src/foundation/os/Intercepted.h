#pragma once

// The calls of the floor that go to the C library (src/foundation/os/Intercepted.cpp).
//
// Routes
//   The routes of the raw system call primitive in a build with
//   ThreadSanitizer, for a call that can block and for a call that opens or
//   closes a descriptor, and in a build with ThreadSanitizer or
//   AddressSanitizer, for a map and an unmap (the sanitizers of
//   foundation/os/Syscall.h).  Only src/foundation/os/Syscall.cpp calls them,
//   and only a build with one of the two sanitizers.
//
// Process calls
//   fork of the C library, in each build.  The deny row of the starts in
//   utils/rule-table.txt refuses a raw clone and fork: the C library runs the
//   fork hooks and keeps the state of its threads in the child.  Only the
//   child door src/foundation/os/ChildProcess.cpp calls it.  The child door
//   issues wait4 raw, and it ends a child through the exit door of
//   foundation/os/Syscall.h (detail::ChildExitDoor).  A build with
//   ThreadSanitizer gives the two calls to wait_intercepted and
//   exit_intercepted below.
//
// Signal routes
//   The routes of the signal door of foundation/os/SignalWords.h in a build
//   with ThreadSanitizer: sigaction, raise and kill of the C library, which
//   the sanitizer intercepts.  Only src/foundation/os/Syscall.cpp calls them,
//   and only a build with ThreadSanitizer.

#include <foundation/os/SignalWords.h>

#include <cstdint>

namespace foundation::os::detail {

// fork of the C library.  In the parent, the id of the child, above zero.  In
// the child, zero.  On an error, -E for the error number E.
[[nodiscard]] long fork_process() noexcept;

// Issues a read, a write or a wait4 through the function of the C library
// that ThreadSanitizer intercepts, with the words of the raw call.  The
// result is the word of the kernel: a value, or -E for the error number E.
// These are the only calls of Syscall that can block and that go through the
// C library.  The sanitizer does not intercept the clock_nanosleep of the C
// library, so that call stays raw (enter_sleep).
// src/foundation/os/Syscall.cpp refuses a blocking call with no route at
// compile time.
//
// The read and the write have the attribute nothrow and no noexcept
// specifier.  src/foundation/os/Intercepted.cpp tells why.  The C library
// declares wait4 nothrow, so its route is noexcept.
[[nodiscard, gnu::nothrow]] long read_intercepted(std::uint64_t descriptor, std::uint64_t address, std::uint64_t count);
[[nodiscard, gnu::nothrow]] long write_intercepted(std::uint64_t descriptor, std::uint64_t address,
                                                   std::uint64_t count);
[[nodiscard]] long wait_intercepted(std::uint64_t child, std::uint64_t status, std::uint64_t options,
                                    std::uint64_t usage) noexcept;

// _exit of the C library, the exit of the child door in a build with
// ThreadSanitizer (detail::ChildExitDoor of foundation/os/Syscall.h).  The
// interceptor of the sanitizer runs its exit steps, and the process then ends
// with CODE, or with the exit code of the sanitizer after a report.  The
// attribute nothrow has the reason of read_intercepted.
[[noreturn, gnu::nothrow]] void exit_intercepted(std::uint8_t code);

// Issues a map or an unmap through the function of the C library that
// ThreadSanitizer or AddressSanitizer intercepts, with the words of the raw
// call.  The result is the word of the kernel: the address of the map or
// zero, or -E for the error number E.  Only the interceptors of mmap and
// munmap reset the shadow of the range, and the interceptors of
// ThreadSanitizer also free its sync objects.  The system call hooks of the
// two calls are empty, and the sanitizer has no interface for a map (the
// owner decision of 2026-11-14).  The interceptor of AddressSanitizer resets
// a large range with a new map of its shadow pages, where an unpoison of the
// range writes one byte of shadow for each 8 bytes.  The two functions of the
// C library are not cancellation points, so the two routes are noexcept.
// Only a build with one of the two sanitizers compiles them.
[[nodiscard]] long map_intercepted(std::uint64_t address, std::uint64_t length, std::uint64_t protection,
                                   std::uint64_t flags, std::uint64_t descriptor, std::uint64_t offset) noexcept;
[[nodiscard]] long unmap_intercepted(std::uint64_t address, std::uint64_t length) noexcept;

// Issues prctl(PR_SET_NAME) through the function of the C library that
// ThreadSanitizer or AddressSanitizer intercepts, with the address of the
// name of the raw call.  The interceptor keeps the name of the calling
// thread, and each report of the sanitizer names the thread with it.  The
// result is the word of the kernel: zero, or -E for the error number E.  The
// C library declares prctl nothrow, so the route is noexcept.  Only a build
// with one of the two sanitizers compiles it.
[[nodiscard]] long name_thread_intercepted(std::uint64_t name) noexcept;

// The routes of the signal door in a build with ThreadSanitizer.  Each gives
// the word of the kernel: zero, or -E for the error number E.
//   exchange_signal_action_intercepted
//                 sigaction with the action NEXT, which writes the action
//                 before it into PREVIOUS.  The C library gives the action
//                 its own restorer.  The sanitizer gives the kernel its own
//                 handler, and PREVIOUS is the action as the door put it
//   read_signal_action_intercepted
//                 sigaction with no new action
//   raise_intercepted
//                 raise: the sanitizer delivers the signal before it returns
//   kill_intercepted
//                 kill of the process PROCESS: the sanitizer delivers a signal
//                 of the own process before it returns
// The four calls of the C library are no cancellation points, so the routes
// are noexcept.
[[nodiscard]] long exchange_signal_action_intercepted(SignalNumber number, KernelSignalAction const& next,
                                                      KernelSignalAction& previous) noexcept;
[[nodiscard]] long read_signal_action_intercepted(SignalNumber number, KernelSignalAction& current) noexcept;
[[nodiscard]] long raise_intercepted(SignalNumber number) noexcept;
[[nodiscard]] long kill_intercepted(std::int32_t process, SignalNumber number) noexcept;

// What a futex call does for the sanitizer: a wake publishes the writes of
// the thread on the word, and a wait can see the writes of a wake.
enum class FutexRole : std::uint8_t {
    wake,
    wait,
    other,
};

// One raw futex call: its role and its six argument words.
struct FutexCall {
    FutexRole role = FutexRole::other;
    std::uint64_t address = 0;
    std::uint64_t operation = 0;
    std::uint64_t value = 0;
    std::uint64_t timeout = 0;
    std::uint64_t second_address = 0;
    std::uint64_t third_value = 0;
};

// Tells ThreadSanitizer of a raw futex call before the call.  A wake
// publishes the writes of the thread on the word, and the thread is in a
// blocking call until leave_futex.
void enter_futex(FutexCall const& call) noexcept;

// Tells ThreadSanitizer of a raw futex call after the call, with the word
// RESULT of the kernel.  The thread is out of the blocking call, and a wait
// that ended with no error sees the writes that a wake on the word published.
void leave_futex(FutexCall const& call, long result) noexcept;

// Tells ThreadSanitizer that the thread is in a blocking call until
// leave_waiting_call, so a handler of a signal runs at once.  It is for a raw
// call that can wait and that has no hook which marks the wait.
void enter_waiting_call() noexcept;

// Tells ThreadSanitizer that the thread is out of the blocking call, with the
// word RESULT of the kernel.
void leave_waiting_call(long result) noexcept;

// One raw clock_nanosleep: the clock, the flags, the address of the requested
// time and the address of the time that remains.
struct SleepWords {
    std::uint64_t clock = 0;
    std::uint64_t flags = 0;
    std::uint64_t request = 0;
    std::uint64_t remain = 0;
};

// Tells ThreadSanitizer of a raw clock_nanosleep before the call.  The
// sanitizer checks the read of the requested time.  Then the thread is in a
// blocking call until leave_sleep, and a handler of a signal runs at once.
void enter_sleep(SleepWords const& words) noexcept;

// Tells ThreadSanitizer of a raw clock_nanosleep after the call, with the word
// RESULT of the kernel.  The thread is out of the blocking call, and then the
// sanitizer sees the write of the time that remains.
void leave_sleep(SleepWords const& words, long result) noexcept;

// Tells ThreadSanitizer of a raw close of DESCRIPTOR before the call.  The
// sanitizer checks the close against each use of the descriptor in a
// different thread, and then it clears its state of the descriptor.  So a
// later descriptor with the same number starts with no state.
void enter_close(std::uint64_t descriptor) noexcept;

// Tells ThreadSanitizer of a raw close after the call, with the word RESULT
// of the kernel.
void leave_close(std::uint64_t descriptor, long result) noexcept;

// One raw open of the *at family: the call, the directory, the address of the
// path, and the two last words.  For openat they are the flags and the mode,
// and for openat2 the address and the size of the struct open_how.
enum class OpenCall : std::uint8_t {
    openat,
    openat2,
};

struct OpenWords {
    OpenCall call = OpenCall::openat;
    std::uint64_t directory = 0;
    std::uint64_t path = 0;
    std::uint64_t third = 0;
    std::uint64_t fourth = 0;
};

// Tells ThreadSanitizer of a raw open before the call.  The sanitizer checks
// the read of the path, and for openat2 the read of the struct open_how,
// against each write of another thread.  The sanitizer keeps no state of a
// new descriptor that a hook can give.
void enter_open(OpenWords const& words) noexcept;

// Tells ThreadSanitizer of a raw open after the call, with the word RESULT of
// the kernel.
void leave_open(OpenWords const& words, long result) noexcept;

}  // namespace foundation::os::detail
