#pragma once

// The child door of the base: the steps that start a child process with its
// standard error on a pipe, read that pipe, wait for the end of the child,
// end a child, and limit the address space of a child.
//
// The door file src/foundation/os/ChildProcess.cpp issues pipe2, dup3, read,
// close, getrlimit and setrlimit through the raw primitive of
// foundation/os/Syscall.h, and it reads /proc/self/status through the file
// door of foundation/os/File.h.  It calls
// fork, waitpid and _exit of the C library through the floor of
// src/foundation/os/Intercepted.cpp (decision D12 of
// misc/01_10_2026_quarantine.md).  So this header includes no system header.
//
// The steps take and give raw descriptor words, so each one is in the
// namespace detail.  The process door of fixy/os/Process.h is the one caller.
// It gives the steps a type for the child and a gate of the Test context.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

// How a child process ended: by an exit with a code, or by a signal.
enum class ChildEndKind : std::uint8_t {
    exited,
    signaled,
};

// The end of a child process: the exit code or the number of the signal.
// has_core_dump is true when a signal ended the child and the kernel wrote
// its core dump.
struct ChildEnd {
    ChildEndKind kind = ChildEndKind::exited;
    std::uint8_t number = 0;
    bool has_core_dump = false;
};

// The end that a status word of waitpid tells.  A wait of the child door
// gives the end of its word through the same decode.  The decode has no
// effect, so a test can read the decode of a word that no child of the test
// gives, such as a word with the bit of a core dump.
[[nodiscard]] ChildEnd decode_child_end(std::int32_t status_word) noexcept;

// The exit code of a child whose redirection of its standard error failed.
// The child ends before its body runs.
inline constexpr std::uint8_t kChildSetupFailed = 127;

namespace detail {

// The result of a start on the two sides of the fork.  In the parent, child
// is the id of the child, above zero, and error_output is the read end of
// the pipe that holds the standard error of the child.  In the child, child
// is zero and error_output is -1.
struct ChildStart {
    std::int32_t child = 0;
    std::int32_t error_output = -1;
};

// Opens a pipe with O_CLOEXEC, and forks.  The child puts the write end of
// the pipe on its standard error, closes the two ends, and gets ChildStart
// with child zero.  A child whose redirection fails ends at once with
// kChildSetupFailed.  The parent closes the write end and gets the id of
// the child and the read end.  On an error of the pipe or of the fork, the
// parent gets the error and keeps no descriptor.
//
// Core dump
//   A child of the door dies by design, as a death test or an attack, so the
//   child makes itself not dumpable (PR_SET_DUMPABLE 0), and the kernel
//   writes no core dump of it on any host.  A core limit does not do that.
//   A core pattern that pipes to a handler, such as systemd-coredump, ignores
//   a limit of 0.  qemu-user sets its own limit before it ends on the signal
//   of the guest, so a limit of 1 byte does not hold there.  A debugger that
//   is not root then cannot attach to the child.
//
// The child of a process with threads has only the thread that called the
// start.  A lock that a different thread held at the fork stays held in the
// child.  So the code that the child runs must use only what is safe after a
// fork.
[[nodiscard]] core::Result<ChildStart, Errno> start_child_() noexcept;

// Makes the calling child dumpable again (PR_SET_DUMPABLE 1), after the
// start made it not dumpable (the core dump).  The kernel lets a tracer with
// no CAP_SYS_PTRACE read the memory and the links of /proc/PID/fd only of a
// dumpable tracee.  A signal that ends a dumpable child can write a core
// dump.  A failure ends the child with kChildSetupFailed.
void make_child_dumpable_() noexcept;

// Reads the next bytes of the standard error of a child into bytes, again
// after an eintr, and gives the part of bytes that the read filled.  The part
// is empty at the end of the output, when the child and each copy of the
// write end are closed.
[[nodiscard]] core::Result<core::View<char>, Errno> read_child_output_(std::int32_t error_output,
                                                                       core::View<char> bytes) noexcept;

// Closes the read end that start_child_ gave.
void close_child_output_(std::int32_t error_output) noexcept;

// Waits until the child ends, again after an eintr, and gives its end.  The
// wait also removes the child from the process table.
[[nodiscard]] core::Result<ChildEnd, Errno> wait_child_(std::int32_t child) noexcept;

// How wait_child_event_ waits: until the child changes, or not at all.
enum class ChildWait : std::uint8_t {
    block,
    poll,
};

// What a wait of a child tells: the child still runs, it ended, or it
// stopped.  Only a child that the caller traces stops.
enum class ChildChange : std::uint8_t {
    running,
    ended,
    stopped,
};

// The change of a child.  end holds the end of a child that ended, and
// stop_signal the signal word of a stop.  A stop of a system call under
// PTRACE_O_TRACESYSGOOD has the word SIGTRAP | 0x80.
struct ChildEvent {
    ChildChange change = ChildChange::running;
    ChildEnd end{};
    std::uint8_t stop_signal = 0;
};

// Gives the next change of the child, again after an eintr.  ChildWait::poll
// gives the change running at once for a child that runs.  A child that ended
// leaves the process table.
[[nodiscard]] core::Result<ChildEvent, Errno> wait_child_event_(std::int32_t child, ChildWait mode) noexcept;

// Ends the calling process with code, and runs no exit hook and no static
// destructor.  The child of a start ends here when its body returns.
[[noreturn]] void exit_child_(std::uint8_t code) noexcept;

// Sets the soft limit of the address space of the calling process
// (RLIMIT_AS) to the size of its address space at the call and margin more,
// and at most to its hard limit (the address-space limit).  The size is the
// line VmSize of /proc/self/status.  A process of a sanitizer maps terabytes
// of shadow, so the limit starts at the size of the process and not at zero.
// A map past the limit then fails with ENOMEM, and the allocator of the C
// library gives a null pointer.  The door gives the error of the read, einval
// for a status with no VmSize line, or the error of the system call.  The
// limit stays until the end of the process.
[[nodiscard]] core::Result<core::Unit, Errno> limit_address_space_(core::ByteCount margin) noexcept;

}  // namespace detail

}  // namespace foundation::os
