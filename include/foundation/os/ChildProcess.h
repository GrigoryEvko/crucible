#pragma once

// The child door of the base: the steps that start a child process with its
// standard error on a pipe, start a program in a child (the start of a
// program), read that pipe, wait for the end of the child, end a child, and
// limit the address space of a child.
//
// The door file src/foundation/os/ChildProcess.cpp issues pipe2, dup3, read,
// write, close, close_range, execve, getrlimit, setrlimit, prctl and wait4
// through the raw primitive of foundation/os/Syscall.h, and it ends a child
// through the exit door of that header (detail::ChildExitDoor).  It opens
// /dev/null through the door of the paths of the process
// (foundation/os/ProcessPath.h), and it reads /proc/self/status through the
// file door of foundation/os/File.h.  It calls fork of the C library through
// the floor of src/foundation/os/Intercepted.cpp (decision D12 of
// misc/01_10_2026_quarantine.md).  So this header includes no system header.
//
// The steps take and give raw descriptor words, so each one is in the
// namespace detail.  The process door of fixy/os/Process.h is the one caller.
// It gives the steps a type for the child and a gate of the Test context.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/core/Algorithms.h>
#include <foundation/core/Choice.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FlagAdmitted.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/RootSet.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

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

// The end that a status word of wait4 tells, as the macros of <sys/wait.h>
// read it.  A wait of the child door gives the end of its word through the
// same decode.  The decode has no effect, so a test can read the decode of a
// word that no child of the test gives, such as a word with the bit of a core
// dump.
[[nodiscard]] ChildEnd decode_child_end(std::int32_t status_word) noexcept;

// The exit code of a child whose redirection of its standard error failed.
// The child ends before its body runs.
inline constexpr std::uint8_t kChildSetupFailed = 127;

// Start of a program
//   start_program_ starts a program in a child process: a fork, and in the
//   child the exec of the program with an argument list and an environment
//   that the parent built.  The parent builds each text and each pointer of
//   the exec before the fork, so the child computes nothing.
//
//   Before the fork the parent opens two pipes with O_CLOEXEC, the status
//   pipe and the output pipe, and opens the null device beneath the dev root
//   of a root set with O_CLOEXEC.  Each of
//   the five descriptors must be at 3 or above, because the child puts its
//   standard descriptors at 0, 1 and 2.  A process that closed a standard
//   descriptor gives a lower one, and the start gives ebadf at the step pipe.
//
//   The child makes raw system calls only, through the keys that its caller
//   gave, and a failed step ends it through the exit door of
//   foundation/os/Syscall.h: no allocation, no lock, no call of the C library
//   and no read of a variable of the C library.  A raw call is the system call
//   instruction, so it takes no lock that another thread of the parent held at
//   the fork.  In a build with ThreadSanitizer, the write of a failed step and
//   the exit go through write and _exit of the C library, and each close goes
//   between the hooks of the sanitizer (the sanitizers of
//   foundation/os/Syscall.h).  POSIX lets the child of a process with threads
//   call write and _exit, because each is async-signal-safe.  The interceptor
//   of fork of the sanitizer holds the locks of its runtime across the fork,
//   and it releases them in the child, so its interceptors and its hooks run
//   there.  The child runs these steps:
//   1. dup3 of the write end of the output pipe onto 1 and onto 2, and of
//      /dev/null onto 0.  A program that reads its input reads its end at
//      once, and a program never waits on the input of its parent.
//   2. The close of each descriptor from 3 up, other than the write end of
//      the status pipe: two calls of close_range around it.  A kernel older
//      than 5.9 gives enosys, and the child then closes each descriptor from
//      3 up to the soft limit of open files with one close for each (the
//      fallback row close_descriptor_range of foundation/os/KernelFloor.h).
//      DescriptorClose::each_descriptor takes that path on each kernel.
//   3. The exec of the program.
//   A failed step writes its step and its errno to the status pipe, and the
//   child ends with kChildSetupFailed.  The status pipe has O_CLOEXEC, so an
//   exec that passes closes it with no byte.
//
//   The parent closes its copies of the write ends and of /dev/null, and
//   reads the status pipe.  The end of the pipe with no byte is an exec that
//   passed: the parent gets the id of the child and the read end of the
//   output pipe.  A record of a step is a start that failed: the parent waits
//   for the child, closes the output pipe and gives the step with its errno.
//   So a failed start leaves no child and no descriptor.
//
//   Fork hooks and signals between the fork and the exec.  The fork of the C
//   library runs the fork hooks of the process in the child, and the child
//   makes raw calls only after them.  The tree registers one hook through
//   the fork hook door of fixy/os/ThreadTasks.h: forget_records_in_child of
//   src/fixy/session/Watch.cpp:106, which install_hooks_ registers at
//   Watch.cpp:171.  It reads and stores atomic words of the table of the
//   watch, with no lock, no allocation and no system call, so it is safe in
//   the child.  The C library and the sanitizer
//   runtime run their own.  The child keeps the signal mask of the thread
//   that started it, because the base issues no rt_sigprocmask outside the
//   block of SIGPIPE (foundation/os/PipeSignal.h), and that block ends with
//   the write that holds it.  So a signal can run a handler of the parent in
//   the child before the exec.  The handlers of the base are the fatal
//   handlers of fixy/os/Signal.h, which write their report with no lock and
//   no allocation, so each is async-signal-safe and safe there.  The exec
//   resets each handler to its default.  The program starts in the working
//   directory of the parent.

// The largest count of the texts of an argument list or of an environment,
// and of their characters with the zero after each text.
inline constexpr std::size_t kProgramTexts = 64;
inline constexpr std::size_t kProgramTextBytes = 16384;

// The reason that a list of program texts refuses a text.
enum class ProgramTextError : std::uint8_t {
    // The text holds a zero, which would end it early in the exec.
    holds_zero,
    // The list holds kProgramTexts texts.
    too_many_texts,
    // The characters of the list and of the text pass kProgramTextBytes.
    too_many_bytes,
};

// The texts of an argument list or of an environment of a program, each with
// a zero after it, in one buffer (the start of a program).  An append that
// fails leaves the list as it was.
class ProgramTexts {
public:
    // Appends the characters of the parts, one after the other, as one text.
    // Complexity: linear in the characters of the parts.
    template <class... Parts>
        requires(std::is_same_v<Parts, core::TextView> && ...)
    [[nodiscard]] core::Result<core::Unit, ProgramTextError> append(Parts... parts) noexcept {
        std::size_t const count = (parts.size() + ... + std::size_t{0});
        bool const has_zero = (core::find(parts, '\0').is_some() || ...);
        if (has_zero) return core::err(ProgramTextError::holds_zero);
        if (starts_.size() == kProgramTexts) return core::err(ProgramTextError::too_many_texts);
        if (count + 1 > kProgramTextBytes - bytes_.size()) return core::err(ProgramTextError::too_many_bytes);
        std::uint16_t const start = static_cast<std::uint16_t>(bytes_.size());
        static_cast<void>(starts_.append(start).expect("the count of the texts was checked"));
        (bytes_.append(parts).expect("the count of the characters was checked"), ...);
        bytes_.append('\0').expect("the count of the characters was checked");
        return core::Unit{};
    }

    // The count of the texts.
    [[nodiscard]] std::size_t size() const noexcept { return starts_.size(); }

    // The text at index, without its zero, or no value at or past size().
    [[nodiscard]] core::Option<core::TextView> text(std::size_t index) const noexcept {
        if (index >= starts_.size()) return core::none;
        std::size_t const start = *starts_.view().get(index).expect("the index is below the count");
        std::size_t const end = index + 1 < starts_.size()
                                  ? std::size_t{*starts_.view().get(index + 1).expect("the next text is there")}
                                  : bytes_.size();
        return core::Option<core::TextView>::some(
            bytes_.view().window(start, end - start - 1).expect("the text is in the list"));
    }

    // Each character of the list, with the zero after each text.
    [[nodiscard]] core::TextView bytes() const& noexcept { return bytes_.view(); }
    void bytes() const&& = delete("the characters of a temporary list end with the full expression");

    // The start of each text in bytes(), in the order of the texts.
    [[nodiscard]] core::View<std::uint16_t const> starts() const& noexcept { return starts_.view(); }
    void starts() const&& = delete("the starts of a temporary list end with the full expression");

private:
    core::FixedText<kProgramTextBytes> bytes_{};
    core::FixedList<std::uint16_t, kProgramTexts> starts_{};
};

// How the child of the start of a program closes its descriptors from 3 up:
// with close_range on a kernel that has it, or with one close for each on
// each kernel (the start of a program).
enum class DescriptorClose : std::uint8_t {
    by_kernel,
    each_descriptor,
};

// The close of the child on a kernel that has close_range: the admitted arm of
// the row close_descriptor_range.  The close that the caller asked for holds.
// A kernel with no close_range closes each descriptor, with no call of this
// arm.
[[nodiscard]] constexpr DescriptorClose
close_with_range(DescriptorClose asked, FlagAdmitted<KernelFlag::close_descriptor_range> const& /*range*/) noexcept {
    return asked;
}

// The step of the start of a program that failed (the start of a program).
enum class ProgramStartStep : std::uint8_t {
    // A pipe, the open of /dev/null, or a descriptor below 3.
    pipe,
    // The fork of the C library.
    fork,
    // A move of a descriptor in the child.
    standard_descriptors,
    // The close of the descriptors from 3 up in the child.
    descriptors,
    // The exec of the program.
    exec,
};

// The failed step of a start of a program and its errno.
struct ProgramStartError {
    ProgramStartStep step = ProgramStartStep::pipe;
    std::uint8_t pad_after_step = 0;
    std::uint16_t pad_before_error = 0;
    Errno error = Errno::eio;
};

// The keys of the calls of the start of a program, and the tags of the open
// of the named file null_device of foundation/os/ProcessPath.h.  The door of
// fixy/os/Process.h makes each key and each tag from the context of its
// caller.
struct ProgramStartKeys {
    SyscallKey<Syscall::pipe2> pipe;
    core::IO io;
    core::Block block;
    SyscallKey<Syscall::dup3> duplicate;
    SyscallKey<Syscall::close_range> close_range;
    SyscallKey<Syscall::close> close;
    SyscallKey<Syscall::getrlimit> limit;
    SyscallKey<Syscall::execve> execute;
    SyscallKey<Syscall::write> write;
    SyscallKey<Syscall::read> read;
};

namespace detail {

// The result of a start of a program in the parent: the id of the child,
// above zero, and the read end of the pipe of its standard output and its
// standard error.
struct ProgramStart {
    std::int32_t child = 0;
    std::int32_t output = -1;
};

// Starts the program at path with the argument list arguments and the
// environment environment (the start of a program).  The first argument of
// the program is the path, and arguments follow it.  Each text of
// environment is NAME=VALUE.  The null device opens beneath the dev root of
// roots.
[[nodiscard]] core::Result<ProgramStart, ProgramStartError>
start_program_(ProgramStartKeys const& keys, RootSetRef const& roots, core::CText path, ProgramTexts const& arguments,
               ProgramTexts const& environment, DescriptorClose close) noexcept;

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
// fork.  The start makes only raw calls in the child: dup3, the two closes
// and prctl, and a failed step ends the child through the exit door of
// foundation/os/Syscall.h.  A raw call takes no lock.  In a build with
// ThreadSanitizer, each close goes between the hooks of the sanitizer, and
// the exit goes through _exit of the C library, as at the start of a
// program.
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

// Ends the calling process with code through the exit door of
// foundation/os/Syscall.h: a raw exit_group, which runs no exit hook, no
// static destructor and no flush of a stream of the C library.  A build with
// ThreadSanitizer goes through _exit of the C library, whose interceptor runs
// the exit steps of the sanitizer and flushes stdout and stderr.  The child
// of a start ends here when its body returns.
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
