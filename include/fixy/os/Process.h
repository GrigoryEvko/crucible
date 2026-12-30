#pragma once

// The process doors of fixy.
//
// Identity door
//   The id of the calling process, the id of the calling thread and the
//   effective user id of the process, as the kernel gives them.  The door file
//   src/fixy/os/ProcessIdentity.cpp issues getpid, gettid and geteuid with the raw
//   primitive of foundation/os/Syscall.h.  The three calls cannot fail.  Each
//   read takes a context that admits the row of the family of the calls in the
//   syscall catalog, the family of the reads of the process state.
//
//   The id of the pid namespace of the process is the inode number of the
//   namespace file /proc/self/ns/pid.  The file door of fixy/os/Fs.h reads it
//   (read_pid_namespace), because the read is a status read of a file.  The
//   number identifies a namespace only on one kernel: the first pid namespace
//   of each kernel has the same number.  The kernel can give the number of a
//   namespace that ended to a new namespace, and each process of the old one
//   ended before that.
//
// Process probe
//   probe_process(ctx, process) tells if a process of the id process lives.
//   The door file opens a descriptor of the process with the raw pidfd_open,
//   and it closes the descriptor at once.  The answer is one of three:
//     alive     the open gave a descriptor.  A child that ended and that its
//               parent did not wait for, a zombie, holds its id, so it is
//               alive
//     gone      the kernel holds no process of the id (esrch)
//     unknown   each other error, such as emfile when the process holds its
//               largest count of descriptors
//   detail::judge_probe_error_ gives the answer of each error.  An error
//   eperm counts as alive, because the kernel refuses only a process that it
//   holds.  The kernel reads the id as a signed word of 32 bits.  So the id
//   zero, an id above 2^31 - 1, and the id of a thread that is not the first
//   thread of its process give an error other than esrch, and the answer
//   unknown.
//
//   The answer is a fact of the time of the call.  The kernel can give a
//   free id to a new process, so an id that is gone can be alive at the next
//   call.  The kernel reads the id in the pid namespace of the caller, so a
//   process of another namespace is gone or a different process.  The probe
//   reads the process state, so it takes the context of an identity read.
//
// Child door
//   spawn_child(test, body) starts a child process that runs body and then
//   ends with the exit code 0.  A body can take a ForkedChild const&: the
//   proof that it runs in the child, after the fork.  Only the child door
//   builds that proof, so a door that takes it changes the state of the
//   child only, and no parent reaches it.  The standard error of the child
//   goes to a pipe.  wait(std::move(child)) reads that pipe to its end, waits for the
//   end of the child, and gives a ChildReport: the exit code or the signal,
//   and the last kChildOutputCapacity bytes of the standard error.
//   exit_now(test, code) ends the calling process with code, and runs no
//   exit hook and no static destructor.
//
//   The child calls the body one time, and the parent does not call it.  A
//   closure that the caller gives up goes to the once door call_once of
//   foundation/Linear.h in the child.  So a closure that moves a linear
//   capture out is a legal body, and the rule must-consume reads its one
//   call.  A body that the caller lends, and a function, get one call in
//   place.  A lent closure that moves a linear capture out gives the line
//   closure-move-out of must-consume at that call, so give such a body up.
//
//   Each call of the door takes a context that owns the Test capability, so
//   only a test starts a child.  The steps of the child door of
//   foundation/os/ChildProcess.h do the work: the C library forks, waits and
//   ends the process, and the raw primitive opens the pipe and moves its
//   write end onto the standard error.
//
//   A child of a process with threads has only the thread that called
//   spawn_child.  A lock that a different thread held at the fork stays held
//   in the child, and the memory of each other thread stays as it was.  So a
//   body may use only what is safe after a fork: no lock that a different
//   thread can hold, no start of a thread, and no wait for a different
//   thread.  A check that fails and ends the process is safe: the report
//   writes with no lock and no allocation.
//
//   A Child that no wait took waits for its child in its destructor, so no
//   child stays in the process table.  Each copy of the write end of the
//   pipe holds the output open: a different thread that forks while a child
//   runs gives its own child a copy, and a wait then also waits for the end
//   of that second child.
//
// Address-space limit
//   limit_address_space(test, child, margin) sets the soft limit of the
//   address space (RLIMIT_AS) of the child that runs the call to its size at
//   the call and margin bytes more.  A process of a sanitizer maps terabytes
//   of shadow, so the limit starts at the size of the process, and not at
//   zero.  A request to an allocator past the limit then fails with no touch
//   of a page, so a test of a refused allocation runs on each host with no
//   risk to its memory.  The call takes the ForkedChild proof, so only the
//   body of a child sets a limit, and the limit ends with the child.
//
// Own page map
//   permit_own_page_map(test, child) lets the child that runs the call read
//   the files of /proc/self that show its memory.  The kernel refuses them to
//   a process that is not dumpable, as each child is at its start.
//
// Wait with a limit
//   wait_within(std::move(child), limit) waits for the end of the child for
//   at most limit, and it reads no byte of the standard error of the child
//   while the child runs.  So a child that fills its pipe keeps it full, and
//   its next write blocks.  When the limit passes, the door ends the child
//   with SIGKILL (kLimitSignal), and is_ended_at_limit() of the report is
//   true.  After the end, the wait reads the pipe to its end, and the report
//   holds its last bytes.  The wait looks at the child one time in each tick
//   of 100 microseconds, so it sees an end at most one tick late.
//
// Traced child
//   spawn_traced_child(test, memory, body) starts a child as spawn_child
//   does, and the calling thread becomes its tracer.  The child calls
//   PTRACE_TRACEME and stops itself with SIGSTOP before its body runs.  A
//   host that refuses the trace gives the error eperm.  The child has the
//   option PTRACE_O_EXITKILL, so it ends when its tracer ends.
//
//   memory tells what the tracer can read.  TracedMemory::sealed keeps the
//   child not dumpable (the core dump of foundation/os/ChildProcess.h): the
//   tracer reads the stops of the child, and the kernel refuses a read of its
//   memory and of the links of /proc/PID/fd.  TracedMemory::readable makes
//   the child dumpable before it stops, so the tracer reads them too, and a
//   signal that ends the child can write a core dump.
//
//   wait_within(std::move(traced), limit) runs the traced child to its end.
//   trace_within(std::move(traced), limit, visit) also stops the child at
//   each entry and each exit of a system call, and calls visit with the stop.
//   A visit that gives Visit::stop of foundation/os/Directory.h ends the child
//   there with SIGKILL, so the system call of an entry stop does not run.
//   Each wait of a traced child delivers each signal of the child, so a
//   signal ends a traced child as it ends a child with no tracer.  The one
//   exception is a stop signal: the tracer drops it, so a traced child never
//   stays in a stop.  Each wait of a traced child has a limit, and it reads
//   no output while the child runs (the wait with a limit).  A TracedChild
//   that no wait took ends its child with SIGKILL in its destructor.
//
//   The kernel takes the requests of a tracer only from the thread that
//   started the child.  So the start and the wait of a traced child run on
//   one thread.
//
//   spawn_traced_child mints the key of ptrace from its context
//   (mint_grant_key of fixy/os/GrantKey.h).  The TracedChild keeps the key,
//   the wait gives it to the run, and the run gives it to each stop, so each
//   ptrace call of a wait and of a stop holds the key of the mint.  The empty
//   TracedChild is the one that a move or a wait left, so a TracedChild
//   always holds a key.
//
// Start of a program
//   start_program(ctx, roots, path, arguments, environment) starts the
//   program at path in a child process: a fork, then the exec of the
//   program.  The parent builds each text of the exec and opens the null
//   device beneath the dev root of roots before the fork, and the child runs
//   the steps of the start of a program of foundation/os/ChildProcess.h: raw
//   calls only, the output pipe on its standard output and its standard
//   error, the null device on its standard input, the close of each other
//   descriptor, and the exec.  The first argument of the program is its
//   path, and ProgramArguments follow it.
//
//   The program gets the CPUs of the thread that starts it.  A thread that the
//   thread door put into one L3 group gives it the CPUs of its own starter, because
//   the program can live longer than that place (fixy/os/StarterCpus.h).
//
//   The environment of the program holds only the entries of its
//   ProgramEnvironment, and no entry of the environment of the parent: the
//   C library owns that environment, and the base reads none of it.  A
//   program of the tree takes its switches as typed values or as the reserved
//   arguments of fixy/os/Args.h, which its caller puts into its
//   ProgramArguments.  A named entry takes an EnvironmentName, which holds
//   only letters, digits and '_', and does not start with a digit.
//
//   A failed step gives the step and its errno (ProgramStartError).  An
//   exec that fails gives the step exec with the errno of execve, such as
//   enoent for a path with no file, and the door leaves no child and no
//   descriptor.  A ProgramChild names the program that runs.  It is linear:
//   the caller ends it with wait_program, wait_program_within or
//   stop_program, each of which gives the ChildReport of the program.  A
//   ProgramChild that no door ended sends SIGKILL to its program and waits
//   for its end in its destructor, so no child stays in the process table.
//
//   The gate is the row of the calls of the door, not the Test capability:
//   execve, whose family also holds clone, the call of the fork, and the
//   clock wait of wait_program_within.  The door makes the key of each raw
//   call of the start from the context (mint_grant_key of fixy/os/GrantKey.h).
//
// Copy of an owner
//   A child of a fork holds a copy of each Child, TracedChild and ProgramChild
//   of its parent.  The process that the copy names is a child of the parent,
//   and the pipe of its output is one for the two processes.  So the copy must
//   send no signal, and it must read no byte of the output.  Each owner keeps
//   the process that started its child (OwnerProcess of foundation/os/Fork.h).
//   In each other process the owner gives up no parts: it closes its copy of
//   the read end, each wait gives the error echild, and the end of the owner
//   does nothing more.
//
// This header includes no system header.  The door file src/fixy/os/Process.cpp
// issues each ptrace call and the open of the probe, and src/fixy/os/Signal.cpp
// raises SIGSTOP and sends SIGKILL.

#include <fixy/atoms/Syscall.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/MonotonicClock.h>
#include <fixy/os/Path.h>
#include <fixy/os/StarterCpus.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Text.h>
#include <foundation/core/TextJoin.h>
#include <foundation/core/Values.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Lift.h>
#include <foundation/effects/Row.h>
#include <foundation/os/ChildProcess.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/reflect/TypeList.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::process {

namespace eff = ::foundation::effects;

// The id of a process: the id of its thread group, which getpid gives.
enum class ProcessId : std::uint32_t {
};

// The id of a thread, which gettid gives.  The id of the first thread of a
// process is the id of the process.
enum class ThreadId : std::uint32_t {
};

// The id of a user.  The effective user id of a process owns each file that
// the process makes, with no change of its file system id.
enum class UserId : std::uint32_t {
};

// The id of a pid namespace: the inode number of its namespace file (the
// identity door).
enum class PidNamespaceId : std::uint64_t {
};

// The answer of the probe of a process (the process probe).
enum class ProcessState : std::uint8_t {
    alive,
    gone,
    unknown,
};

namespace detail {

// The answer of the probe for an error of the open (the process probe).
[[nodiscard]] constexpr ProcessState judge_probe_error_(::foundation::os::Errno error) noexcept {
    if (error == ::foundation::os::Errno::esrch) return ProcessState::gone;
    if (error == ::foundation::os::Errno::eperm) return ProcessState::alive;
    return ProcessState::unknown;
}

// The calls of the two door files.  Each one takes the key of its system call
// (fixy/os/GrantKey.h).  current_user_ gives the effective user id of the
// process (geteuid), which cannot fail.
[[nodiscard]] ProcessId current_process_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::getpid> key) noexcept;
[[nodiscard]] ThreadId current_thread_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::gettid> key) noexcept;
[[nodiscard]] ProcessState probe_process_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::pidfd_open> key,
                                          ProcessId process) noexcept;
[[nodiscard]] UserId current_user_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::geteuid> key) noexcept;

}  // namespace detail

// The row comes from the syscall atom, so the gate and the catalog in
// fixy/atoms/Syscall.h cannot disagree.  The catalog puts getpid and gettid
// in the family of the reads of the process state, which lifts IO and
// Nondet: the id of a process or a thread changes from run to run.
using identity_row_t =
    eff::lift_row_t<::fixy::atom::syscall::family<::fixy::atom::syscall::SyscallFamily::ReadOnlyState>>;

template <typename Ctx>
concept CtxFitsIdentityRead = eff::IsCtx<Ctx> && eff::CtxAdmits<Ctx, identity_row_t>;

// The id of the calling process.
template <eff::IsCtx Ctx>
    requires CtxFitsIdentityRead<Ctx>
[[nodiscard]] inline ProcessId current_process(Ctx const& ctx) noexcept {
    return detail::current_process_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::getpid>(ctx));
}

// The id of the calling thread.
template <eff::IsCtx Ctx>
    requires CtxFitsIdentityRead<Ctx>
[[nodiscard]] inline ThreadId current_thread(Ctx const& ctx) noexcept {
    return detail::current_thread_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::gettid>(ctx));
}

// The id of the calling thread, for a holder of the key of the call that has no
// context there, such as an owner that notes a thread in its cold path.  The holder
// minted the key from a context.
using ThreadIdKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::gettid>;
[[nodiscard]] inline ThreadId current_thread(ThreadIdKey key) noexcept { return detail::current_thread_(key); }

// The effective user id of the process.
template <eff::IsCtx Ctx>
    requires CtxFitsIdentityRead<Ctx>
[[nodiscard]] inline UserId current_user(Ctx const& ctx) noexcept {
    return detail::current_user_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::geteuid>(ctx));
}

// The state of the process of the id process (the process probe).
template <eff::IsCtx Ctx>
    requires CtxFitsIdentityRead<Ctx>
[[nodiscard]] inline ProcessState probe_process(Ctx const& ctx, ProcessId process) noexcept {
    return detail::probe_process_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::pidfd_open>(ctx), process);
}

namespace detail {

// The calls of the test of the main thread, which runs before any context
// exists, so its keys come from this grant set.
using main_thread_syscall_atoms =
    ::foundation::reflect::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::getpid>,
                                ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::gettid>>;

// The grant of the key of the main thread (MainThreadKeyGrant of
// foundation/effects/Effect.h).
struct MainThreadGrant final {};

// The door of a test to the key of the main thread (the definition below the
// grant).
struct TestMainThreadDoor;

}  // namespace detail

}  // namespace fixy::process

// The grant set of the test of the main thread (the grant sets of
// fixy/os/GrantKey.h).
template <>
struct fixy::GrantSet<fixy::process::detail::main_thread_syscall_atoms> final {
    static constexpr bool is_stated = true;
};

namespace fixy::process {

// True when the calling thread is the main thread of its process: the id of
// the thread is the id of the process.  After a fork, the thread that called
// fork is the main thread of the child.  Two system calls, which cannot fail.
[[nodiscard]] inline bool is_process_main_thread() noexcept {
    namespace sc = ::fixy::atom::syscall;
    return std::to_underlying(detail::current_thread_(
               ::fixy::mint_grant_key<sc::SyscallId::gettid, detail::main_thread_syscall_atoms>()))
        == std::to_underlying(detail::current_process_(
            ::fixy::mint_grant_key<sc::SyscallId::getpid, detail::main_thread_syscall_atoms>()));
}

// The source of the init context of the main thread of the process, for the
// entry of the process.  The call ends the process when the calling thread is
// not the main thread, so no second thread holds a context of the brand
// main_thread.  The door is the one holder of the key of that brand in code
// that ships.  The test of the thread costs two system calls, one time at
// the start.  The definition is below the grant.
[[nodiscard]] auto claim_main_init_context() noexcept -> eff::ctx_cap::OnThread<eff::Init, eff::main_thread>;

// A context that can start, wait for and end a child process: one that owns
// the Test capability.  A unit that ships has no such context, because only
// the testing door of foundation/effects/Effect.h mints one.
template <typename Ctx>
concept CtxFitsChildProcess = eff::IsCtx<Ctx> && eff::CtxOwnsCapability<Ctx, eff::Effect::Test>;

// The count of the last bytes of the standard error of a child that a
// ChildReport holds.
inline constexpr std::size_t kChildOutputCapacity = 16384;

// The longest time that a wait with a limit waits for its child (the wait
// with a limit).
using WaitLimit = ::foundation::core::Quantity<::foundation::core::unit::Millisecond, std::uint32_t>;

// The signal that ends a child at the limit of its wait: SIGKILL.
// src/fixy/os/Signal.cpp checks the value against the signal kill of
// foundation/os/SignalWords.h, which its test checks against <signal.h>.
inline constexpr std::uint8_t kLimitSignal = 9;

// The exit code of a child that the host does not let its parent trace.  The
// child ends before its body runs.
inline constexpr std::uint8_t kChildTraceRefused = 126;

// What the tracer of a traced child can read (the traced child): only its
// stops, or also its memory and the links of /proc/PID/fd.
enum class TracedMemory : std::uint8_t {
    sealed,
    readable,
};

namespace detail {

// The door of the child door to the parts of a Child, of a TracedChild, of a
// SyscallStop and of a ChildReport.  Only the functions of this header and
// of src/fixy/os/Process.cpp use it.
struct ChildDoor;

// The key of each ptrace call of a traced child.  spawn_traced_child mints it
// from its context, and the TracedChild, the run of a wait and each stop keep
// it.  The key is an empty class, so it adds no byte to its holder.
using PtraceKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::ptrace>;

// The signals that a wait of a traced child reads by their numbers: SIGTRAP,
// which a stop of a system call carries, and the four stop signals, which
// the tracer drops.  src/fixy/os/Signal.cpp checks each value against the
// signals of foundation/os/SignalWords.h, which its test checks against
// <signal.h>.
inline constexpr std::uint8_t kTrapSignal = 5;
inline constexpr std::uint8_t kStopSignal = 19;
inline constexpr std::uint8_t kTerminalStopSignal = 20;
inline constexpr std::uint8_t kTerminalInputSignal = 21;
inline constexpr std::uint8_t kTerminalOutputSignal = 22;

// How a wait ended: the child ended by itself, or the door ended it at the
// limit of the wait.
enum class WaitEnd : std::uint8_t {
    by_child,
    at_limit,
};

// The id of a child and the read end of its output, which a ChildHold gives up.
struct ChildParts {
    std::int32_t child = 0;
    std::int32_t error_output = -1;
};

// A child that a door of this header started, and the process that started it.  In the child
// itself the id is zero.
struct StartedChild {
    ChildParts parts{};
    ::foundation::os::OwnerProcess process{};
};

// The start of a child of foundation/os/ChildProcess.h for an owner of this header.  The door
// takes the process of the owner before the fork.
[[nodiscard]] ::foundation::core::Result<StartedChild, ::foundation::os::Errno> start_held_child_() noexcept;

// The child process of an owner, the read end of its output, and the process that started the
// child (the copy of an owner).  A move leaves the hold of no process.
class ChildHold final {
public:
    ChildHold(ChildParts parts, ::foundation::os::OwnerProcess process) noexcept : parts_{parts}, process_{process} {}
    ChildHold(ChildHold&& other) noexcept
        : parts_{::foundation::core::exchange(other.parts_, ChildParts{})}, process_{other.process_} {}
    ChildHold(ChildHold const&) = delete("a hold names one process, and a copy would wait for it two times");
    ChildHold& operator=(ChildHold const&) = delete("a hold names one process");
    ChildHold& operator=(ChildHold&&) = delete("a hold names one process for its life");
    ~ChildHold() = default;

    // The id of the child, or zero for the hold of no process.
    [[nodiscard]] std::int32_t child() const noexcept { return parts_.child; }

    // Gives the parts up.  In a child of a fork the hold is a copy, whose process belongs to
    // the parent, so the call closes the read end there and gives the parts of no process.
    [[nodiscard]] ChildParts take() noexcept;

private:
    ChildParts parts_{};
    ::foundation::os::OwnerProcess process_{};
};

}  // namespace detail

// What a wait gives: the end of the child, and the last bytes of its standard
// error.  dropped_bytes() gives the count of the earlier bytes that the
// report does not hold.  Only a wait makes a report, so a report attests to
// the end of a real child: the constructor is private, and the witness row of
// utils/rule-table.txt holds the refusal of a forger.  The move is
// user-provided, so a report is not trivially copyable, and no copy of bytes
// builds one.  The copy is deleted, so no test copies 16 KiB by mistake.
class ChildReport {
public:
    ChildReport(ChildReport&& other) noexcept
        : end_{other.end_}, wait_end_{other.wait_end_}, dropped_bytes_{other.dropped_bytes_}, output_{other.output_} {}
    ChildReport& operator=(ChildReport&&) = delete("a report is the one result of one wait");
    ChildReport(ChildReport const&) = delete("a report holds 16 KiB of output: move it");
    ChildReport& operator=(ChildReport const&) = delete("a report holds 16 KiB of output: move it");

    [[nodiscard]] ::foundation::os::ChildEnd end() const noexcept { return end_; }

    // True when the signal ended the child.
    [[nodiscard]] bool is_signaled_by(std::uint8_t signal) const noexcept {
        return end_.kind == ::foundation::os::ChildEndKind::signaled && end_.number == signal;
    }

    // True when the child exited with the code.
    [[nodiscard]] bool is_exit_with(std::uint8_t code) const noexcept {
        return end_.kind == ::foundation::os::ChildEndKind::exited && end_.number == code;
    }

    // True when the child ran to the limit of a wait with a limit, or a visit of
    // its trace gave Visit::stop, and the door ended it with kLimitSignal (the
    // wait with a limit).
    [[nodiscard]] bool is_ended_at_limit() const noexcept { return wait_end_ == detail::WaitEnd::at_limit; }

    [[nodiscard]] ::foundation::core::TextView output() const& noexcept { return output_.view(); }
    ::foundation::core::TextView
    output() const&& = delete("the output of a temporary report points into an object that the full expression ends");

    [[nodiscard]] std::uint64_t dropped_bytes() const noexcept { return dropped_bytes_; }

private:
    ChildReport() noexcept = default;

    friend struct detail::ChildDoor;

    ::foundation::os::ChildEnd end_{};
    detail::WaitEnd wait_end_ = detail::WaitEnd::by_child;
    std::uint64_t dropped_bytes_ = 0;
    ::foundation::core::FixedText<kChildOutputCapacity> output_{};
};

// The proof that the code that holds it runs in a child of the child door,
// after the fork (the child door).  Only spawn_child builds one, in the
// child, and it gives the body a reference to it.  The proof does not copy
// or move, so it stays in the call of the body.
class ForkedChild final {
public:
    ForkedChild(ForkedChild const&) = delete("the proof belongs to the one call of the body in the child");
    ForkedChild(ForkedChild&&) = delete("the proof belongs to the one call of the body in the child");
    ForkedChild& operator=(ForkedChild const&) = delete("the proof belongs to the one call of the body in the child");
    ForkedChild& operator=(ForkedChild&&) = delete("the proof belongs to the one call of the body in the child");

    // User-provided, as the constructor below: the proof is then neither
    // trivially copyable nor an implicit-lifetime type, so std::bit_cast and
    // std::start_lifetime_as build none from bytes.
    ~ForkedChild() {}

private:
    ForkedChild() noexcept {}

    friend struct detail::ChildDoor;
};

// One child process that runs, and the read end of the pipe of its standard
// error.  Only spawn_child makes a Child that names a process, and wait
// takes it.  A Child that no wait took waits for its child in its
// destructor.  A move or a wait leaves the empty Child, which names no
// process and holds no descriptor, and a wait for it gives the error echild.
// The copy of a Child in a child of a fork is such an empty Child too (the copy
// of an owner).  Each Child holds the clock keys of a deadline wait, which
// spawn_child took from its context.
class [[nodiscard]] Child {
public:
    Child(Child&&) noexcept = default;
    Child& operator=(Child&&) = delete("a Child names one process: wait for it, and keep the report");
    Child(Child const&) = delete("a Child names one process, and a copy would wait for it two times");
    Child& operator=(Child const&) = delete("a Child names one process, and a copy would wait for it two times");

    ~Child();

    [[nodiscard]] ProcessId id() const noexcept {
        return static_cast<ProcessId>(static_cast<std::uint32_t>(held_.child()));
    }

private:
    Child(std::int32_t id, std::int32_t error_output, ::foundation::os::OwnerProcess process,
          ::fixy::time::ClockWaitKeys clocks) noexcept
        : held_{detail::ChildParts{id, error_output}, process}, clocks_{clocks} {}

    friend struct detail::ChildDoor;

    detail::ChildHold held_;
    [[no_unique_address]] ::fixy::time::ClockWaitKeys clocks_;
};

// One child process that the calling thread traces, and the read end of the
// pipe of its standard error (the traced child).  Only spawn_traced_child
// makes a TracedChild that names a process, and a wait takes it.  A
// TracedChild that no wait took ends its child with SIGKILL in its
// destructor.  A move or a wait leaves the empty TracedChild, which names no
// process and holds no descriptor, and a wait for it gives the error echild.
// The copy of a TracedChild in a child of a fork is such an empty TracedChild
// too (the copy of an owner).  Each TracedChild holds the key of ptrace and the
// clock keys of a deadline wait of its mint.
class [[nodiscard]] TracedChild {
public:
    TracedChild(TracedChild&&) noexcept = default;
    TracedChild& operator=(TracedChild&&) = delete("a TracedChild names one process: wait for it, and keep the report");
    TracedChild(TracedChild const&) = delete("a TracedChild names one process, and one thread traces it");
    TracedChild& operator=(TracedChild const&) = delete("a TracedChild names one process, and one thread traces it");

    ~TracedChild();

    [[nodiscard]] ProcessId id() const noexcept {
        return static_cast<ProcessId>(static_cast<std::uint32_t>(held_.child()));
    }

private:
    TracedChild(std::int32_t id, std::int32_t error_output, ::foundation::os::OwnerProcess process,
                detail::PtraceKey key, ::fixy::time::ClockWaitKeys clocks) noexcept
        : held_{detail::ChildParts{id, error_output}, process}, key_{key}, clocks_{clocks} {}

    friend struct detail::ChildDoor;

    detail::ChildHold held_;
    [[no_unique_address]] detail::PtraceKey key_;
    // The seal of each key needs its own byte, so the clock keys go after the
    // hold of the child.
    [[no_unique_address]] ::fixy::time::ClockWaitKeys clocks_;
};

// The builders of the texts of a start of a program and the name of an entry
// of its environment (the start of a program).
class ProgramArguments;
class ProgramEnvironment;
class EnvironmentName;

// One program that a child process runs, and the read end of the pipe of its
// standard output and its standard error (the start of a program).  Only
// start_program makes a ProgramChild, and the caller ends it with
// wait_program, wait_program_within or stop_program.  The type is linear, so
// the rule must-consume refuses a ProgramChild that no door ends.  A
// ProgramChild that no door ended still sends SIGKILL to its program and waits
// for it in its destructor.  A move leaves the empty ProgramChild, which names
// no process and holds no descriptor.  The copy of a ProgramChild in a child of
// a fork is such an empty ProgramChild too (the copy of an owner).  Each
// ProgramChild holds the clock keys of a deadline wait, which start_program took
// from its context.
class [[nodiscard]][[= ::foundation::linear::linear{}]] ProgramChild final {
public:
    ProgramChild(ProgramChild&&) noexcept = default;
    ProgramChild& operator=(ProgramChild&&) = delete("a ProgramChild names one process: end it with a door");
    ProgramChild(ProgramChild const&) = delete("a ProgramChild names one process, and a copy would wait for it twice");
    ProgramChild& operator=(ProgramChild const&) = delete("a ProgramChild names one process");

    ~ProgramChild();

    // The id of the program.  A ProgramChild that names a process holds an
    // id above zero, and the empty one holds zero, so the bits are the id.
    [[nodiscard]] ProcessId id() const noexcept {
        return static_cast<ProcessId>(::foundation::core::bit_cast<std::uint32_t>(held_.child()));
    }

private:
    ProgramChild(std::int32_t id, std::int32_t output, ::foundation::os::OwnerProcess process,
                 ::fixy::time::ClockWaitKeys clocks) noexcept
        : held_{detail::ChildParts{id, output}, process}, clocks_{clocks} {}

    friend struct detail::ChildDoor;

    detail::ChildHold held_;
    [[no_unique_address]] ::fixy::time::ClockWaitKeys clocks_;
};

// The number of a system call on the architecture of the build, as the
// kernel gives it to a tracer.
enum class SyscallNumber : std::uint64_t {
};

// An address in the memory of a traced child.
enum class ChildAddress : std::uint64_t {
};

// The position of an argument of a system call.
enum class SyscallArgument : std::uint8_t {
    first,
    second,
    third,
    fourth,
    fifth,
    sixth,
};

// The count of the arguments of a system call.
inline constexpr std::size_t kSyscallArguments = 6;

// The entry side of a stop of a system call: the number and the argument
// words of the call.  Only the child door makes one.
class SyscallEntry {
public:
    [[nodiscard]] SyscallNumber number() const noexcept { return number_; }

    // An argument word of the call.
    [[nodiscard]] std::uint64_t argument(SyscallArgument which) const noexcept {
        return *arguments_.get(static_cast<std::size_t>(which)).expect("each SyscallArgument names one of six words");
    }

private:
    SyscallEntry(SyscallNumber number,
                 ::foundation::core::FixedArray<std::uint64_t, kSyscallArguments> const& arguments) noexcept
        : number_{number}, arguments_{arguments} {}

    friend struct detail::ChildDoor;

    SyscallNumber number_{};
    ::foundation::core::FixedArray<std::uint64_t, kSyscallArguments> arguments_{};
    // No byte route builds an entry, so each one holds the words of a stop.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The exit side of a stop of a system call: the word that the call gives
// back, a value or -E for the error number E.  Only the child door makes one.
class SyscallExit {
public:
    [[nodiscard]] std::int64_t result() const noexcept { return result_; }

private:
    explicit SyscallExit(std::int64_t result) noexcept : result_{result} {}

    friend struct detail::ChildDoor;

    std::int64_t result_ = 0;
    // No byte route builds an exit, so each one holds the word of a stop.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// One stop of a traced child at the entry or at the exit of a system call,
// which trace_within gives its visitor.  The stop holds the entry or the
// exit, and match gives the side that it holds, so only an entry has a number
// and arguments, and only an exit has a result.  Only trace_within makes a
// stop.  A stop is valid only in the call of the visitor that gets it, while
// the child stays in the stop.
class SyscallStop {
public:
    // The copy is user-provided, so a stop is not trivially copyable, and no
    // copy of bytes builds one.
    SyscallStop(SyscallStop const& other) noexcept : child_{other.child_}, call_{other.call_}, key_{other.key_} {}
    SyscallStop& operator=(SyscallStop const&) = delete("a stop is the view of one stop of the child");

    [[nodiscard]] ProcessId child() const noexcept {
        return static_cast<ProcessId>(static_cast<std::uint32_t>(child_));
    }

    // Calls on_entry with the entry of the call, or on_exit with its exit,
    // and gives the result of that arm.
    template <class OnEntry, class OnExit>
    constexpr auto match(OnEntry&& on_entry, OnExit&& on_exit) const& noexcept {
        return call_.match(static_cast<OnEntry&&>(on_entry), static_cast<OnExit&&>(on_exit));
    }
    template <class OnEntry, class OnExit>
    void match(OnEntry&& on_entry, OnExit&& on_exit) const&& =
        delete("a stop is the view of one stop of the child: match the stop that the visitor gets");

    // Reads the text at address in the memory of the child, up to its zero,
    // into text, which it empties first.  A text longer than the capacity
    // gives enametoolong, and a word that does not read gives the error of the
    // read.  Only the memory of a readable child reads (TracedMemory), and a
    // sealed child gives eio.  The platform is little-endian, so the first byte of each word of
    // the read comes first.  Complexity: O(Capacity), one ptrace call for each
    // eight bytes.
    template <std::size_t Capacity>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    read_text(ChildAddress address, ::foundation::core::FixedText<Capacity>& text) const noexcept;

private:
    SyscallStop(detail::PtraceKey key, std::int32_t child,
                ::foundation::core::OneOf<SyscallEntry, SyscallExit> const& call) noexcept
        : child_{child}, call_{call}, key_{key} {}

    friend struct detail::ChildDoor;

    std::int32_t child_ = 0;
    ::foundation::core::OneOf<SyscallEntry, SyscallExit> call_;
    // The key of the run that made the stop, for the reads of read_text.
    [[no_unique_address]] detail::PtraceKey key_;
};

namespace detail {

struct ChildDoor {
    [[nodiscard]] static Child make(StartedChild started, ::fixy::time::ClockWaitKeys clocks) noexcept {
        return Child{started.parts.child, started.parts.error_output, started.process, clocks};
    }

    // The clock keys that a child holds.
    [[nodiscard]] static ::fixy::time::ClockWaitKeys clocks_of(Child const& child) noexcept { return child.clocks_; }
    [[nodiscard]] static ::fixy::time::ClockWaitKeys clocks_of(TracedChild const& child) noexcept {
        return child.clocks_;
    }

    // The proof of the child.  Only the child branch of spawn_child calls it.
    [[nodiscard]] static ForkedChild make_forked_child() noexcept { return ForkedChild{}; }

    // The parts of the child.  The Child then names no process.
    [[nodiscard]] static ChildParts take(Child& child) noexcept { return child.held_.take(); }

    [[nodiscard]] static TracedChild make_traced(StartedChild started, PtraceKey key,
                                                 ::fixy::time::ClockWaitKeys clocks) noexcept {
        return TracedChild{started.parts.child, started.parts.error_output, started.process, key, clocks};
    }

    // The key of ptrace that the traced child holds.
    [[nodiscard]] static PtraceKey key_of(TracedChild const& child) noexcept { return child.key_; }

    // The parts of the traced child.  The TracedChild then names no process.
    [[nodiscard]] static ChildParts take(TracedChild& child) noexcept { return child.held_.take(); }

    [[nodiscard]] static ProgramChild make_program(StartedChild started, ::fixy::time::ClockWaitKeys clocks) noexcept {
        return ProgramChild{started.parts.child, started.parts.error_output, started.process, clocks};
    }

    [[nodiscard]] static ::fixy::time::ClockWaitKeys clocks_of(ProgramChild const& child) noexcept {
        return child.clocks_;
    }

    // The parts of the program, and the end of the ProgramChild.
    [[= ::foundation::linear::drop_door{}]] [[nodiscard]] static ChildParts take(ProgramChild&& child) noexcept {
        ProgramChild ended{std::move(child)};
        return ended.held_.take();
    }

    // The start of the program at path with the texts of arguments and of
    // environment (the start of a program).  The door takes the process of the
    // owner before the fork.
    [[nodiscard]] static ::foundation::core::Result<StartedChild, ::foundation::os::ProgramStartError>
    start_program(::foundation::os::ProgramStartKeys const& keys, ::foundation::os::RootSetRef const& roots,
                  ::foundation::core::CText path, ProgramArguments const& arguments,
                  ProgramEnvironment const& environment, ::foundation::os::DescriptorClose close) noexcept;

    // The name of checked characters, which check_environment_name checked.
    template <std::size_t Capacity>
    [[nodiscard]] static constexpr EnvironmentName
    make_name(::foundation::core::FixedText<Capacity> const& characters) noexcept;

    [[nodiscard]] static SyscallStop
    make_entry_stop(PtraceKey key, std::int32_t child, SyscallNumber number,
                    ::foundation::core::FixedArray<std::uint64_t, kSyscallArguments> const& arguments) noexcept {
        return SyscallStop{key, child,
                           ::foundation::core::OneOf<SyscallEntry, SyscallExit>{SyscallEntry{number, arguments}}};
    }

    [[nodiscard]] static SyscallStop make_exit_stop(PtraceKey key, std::int32_t child, std::int64_t result) noexcept {
        return SyscallStop{key, child, ::foundation::core::OneOf<SyscallEntry, SyscallExit>{SyscallExit{result}}};
    }

    [[nodiscard]] static std::int32_t child_of(SyscallStop const& stop) noexcept { return stop.child_; }

    [[nodiscard]] static ChildReport make_report() noexcept { return ChildReport{}; }
    static void set_end(ChildReport& report, ::foundation::os::ChildEnd end) noexcept { report.end_ = end; }
    static void set_wait_end(ChildReport& report, WaitEnd wait_end) noexcept { report.wait_end_ = wait_end; }
    static void set_dropped_bytes(ChildReport& report, std::uint64_t count) noexcept { report.dropped_bytes_ = count; }
    [[nodiscard]] static ::foundation::core::FixedText<kChildOutputCapacity>& output(ChildReport& report) noexcept {
        return report.output_;
    }
};

// Reads the output of the child to its end, waits for the child, and gives
// its report.  The descriptor is closed in each case.  A read error closes
// the descriptor first, so a child that still writes ends, and the wait
// cannot block.  Complexity: O(n) in the bytes of the output.
[[nodiscard]] ::foundation::core::Result<ChildReport, ::foundation::os::Errno>
collect_child_(ChildParts parts) noexcept;

// Waits for the end of the child for at most limit, ends it with
// kLimitSignal at the limit, then reads its output to its end and gives its
// report (the wait with a limit).  The descriptor is closed in each case.
// Complexity: one look at the child in each tick, and O(n) in the bytes of
// the output.
[[nodiscard]] ::foundation::core::Result<ChildReport, ::foundation::os::Errno>
collect_child_within_(::fixy::time::ClockWaitKeys clocks, ChildParts parts, WaitLimit limit) noexcept;

// The first step of the child of spawn_traced_child: PTRACE_TRACEME, the
// dumpable flag of a readable child, then a stop by SIGSTOP.  A refused trace
// ends the child with kChildTraceRefused.
void enter_trace_(PtraceKey key, TracedMemory memory) noexcept;

// The parent side of spawn_traced_child: waits for the first stop of the
// child, and gives it the options PTRACE_O_TRACESYSGOOD and
// PTRACE_O_EXITKILL.  A child that ended before its stop gives eperm when it
// exited with kChildTraceRefused, and eio on each other end.  On each error,
// the child is ended and collected, and the descriptor is closed.  The
// TracedChild keeps the key and the process that started the child.
[[nodiscard]] ::foundation::core::Result<TracedChild, ::foundation::os::Errno>
attach_tracer_(PtraceKey key, ::fixy::time::ClockWaitKeys clocks, StartedChild started) noexcept;

// Ends the traced child with SIGKILL, collects it, and closes the descriptor.
void discard_traced_child_(ChildParts parts) noexcept;

// Ends the program of the parts with SIGKILL, reads its output to its end,
// waits for it, and gives its report (the start of a program).  The
// descriptor is closed in each case.
[[nodiscard]] ::foundation::core::Result<ChildReport, ::foundation::os::Errno> stop_program_(ChildParts parts) noexcept;

// Reads the word at address in the memory of the traced child with
// PTRACE_PEEKDATA.
[[nodiscard]] ::foundation::core::Result<std::uint64_t, ::foundation::os::Errno>
peek_child_word_(PtraceKey key, std::int32_t child, ChildAddress address) noexcept;

// The stops at which a wait of a traced child calls its visitor: none, or each
// entry and each exit of a system call.
enum class TraceStops : std::uint8_t {
    signals_only,
    system_calls,
};

// Where a wait of a traced child is: the child runs, or the wait has its end.
enum class TraceState : std::uint8_t {
    running,
    finished,
};

// The state of a wait of a traced child between its steps.  deadline is the
// time of CLOCK_MONOTONIC in nanoseconds at which the wait ends the child.
// pending_signal is the signal that the next resume delivers.  error holds
// the first error of the wait, and the wait then ended the child.  key is
// the key of the TracedChild of the wait, and each stop of the run keeps it.
// clocks are the clock keys of the TracedChild, for the deadline.
struct TraceRun {
    [[no_unique_address]] PtraceKey key;
    [[no_unique_address]] ::fixy::time::ClockWaitKeys clocks;
    ChildParts parts{};
    TraceStops stops = TraceStops::signals_only;
    TraceState state = TraceState::running;
    std::uint8_t pending_signal = 0;
    WaitEnd wait_end = WaitEnd::by_child;
    ::foundation::os::ChildEnd end{};
    std::uint64_t deadline = 0;
    ::foundation::core::Option<::foundation::os::Errno> error{};
};

// Starts a wait of the traced child with the deadline of now plus limit.
[[nodiscard]] TraceRun begin_trace_(PtraceKey key, ::fixy::time::ClockWaitKeys clocks, ChildParts parts,
                                    TraceStops stops, WaitLimit limit) noexcept;

// Resumes the child, and gives its next stop at a system call.  The wait
// delivers each signal of the child, other than a stop signal.  No stop
// means that the run is finished: the child ended, the limit passed, or an
// error came.
[[nodiscard]] ::foundation::core::Option<SyscallStop> next_syscall_stop_(TraceRun& run) noexcept;

// Reads the output of the child of a finished run to its end, closes the
// descriptor, and gives the report, or the first error of the run.
[[nodiscard]] ::foundation::core::Result<ChildReport, ::foundation::os::Errno> end_trace_(TraceRun& run) noexcept;

}  // namespace detail

template <std::size_t Capacity>
::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
SyscallStop::read_text(ChildAddress address, ::foundation::core::FixedText<Capacity>& text) const noexcept {
    namespace core = ::foundation::core;
    namespace os = ::foundation::os;
    constexpr std::uint64_t word_bytes = 8;
    constexpr std::uint64_t byte_bits = 8;
    text = core::FixedText<Capacity>{};
    std::uint64_t at = static_cast<std::uint64_t>(address);
    // Each word either holds the zero or adds eight characters, and a text of
    // Capacity characters ends the loop, so the loop is bounded.
    for (;;) {
        core::Result<std::uint64_t, os::Errno> read = detail::peek_child_word_(key_, child_, ChildAddress{at});
        if (read.is_err()) {
            return core::err(read.err().value_or(os::Errno::eio));
        }
        std::uint64_t const word = std::move(read).value_or(0);
        for (std::uint64_t index = 0; index < word_bytes; ++index) {
            char const character = static_cast<char>((word >> (index * byte_bits)) & 0xFFU);
            if (character == '\0') {
                return core::Unit{};
            }
            if (text.append(character).is_err()) {
                return core::err(os::Errno::enametoolong);
            }
        }
        at += word_bytes;
    }
}

// A body of the child door that takes the proof of the child, in one of two
// forms: a closure that the caller gives up, which the once door calls
// (OnceClosure of foundation/Linear.h), or a lent body, which the door calls
// in place (LentCall).  A closure that the caller gives up can hold a linear
// value, because the once door consumes it.
template <typename Body>
concept ChildBodyTakesProof = ::foundation::linear::OnceClosure<Body, ForkedChild const&>
                           || ::foundation::linear::LentCall<Body&, ForkedChild const&>;

// A body of the child door that takes no argument, in the same two forms.
template <typename Body>
concept ChildBodyTakesNothing = ::foundation::linear::OnceClosure<Body> || ::foundation::linear::LentCall<Body&>;

// A body of the child door: a call with no argument, or a call with the
// proof of the child (the child door).
template <typename Body>
concept ChildBody = ChildBodyTakesNothing<Body> || ChildBodyTakesProof<Body>;

// Starts a child process that runs body, and then ends with the exit code 0
// (the child door).  The parent gets the Child, or the error of the pipe or
// of the fork.  The body runs only in the child, and it may use only what is
// safe after a fork.  A body that takes a ForkedChild gets the proof of the
// child.  A closure that the caller gives up goes to the once door, and a
// lent body or a function gets one call in place (the child door).
template <eff::IsCtx Ctx, typename Body>
    requires CtxFitsChildProcess<Ctx> && ::fixy::time::CtxAdmitsClockWait<Ctx> && ChildBody<Body>
[[nodiscard]] ::foundation::core::Result<Child, ::foundation::os::Errno> spawn_child(Ctx const& test,
                                                                                     Body&& body) noexcept {
    ::fixy::time::ClockWaitKeys const clocks{
        .read = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::clock_gettime>(test),
        .sleep = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::clock_nanosleep>(test)};
    namespace os = ::foundation::os;
    namespace linear = ::foundation::linear;
    // The arm of the start runs the body in the child and ends the child, so
    // the start is a match and not a map.  The match calls the arm one time.
    using Spawned = ::foundation::core::Result<Child, os::Errno>;
    return detail::start_held_child_().match(
        [&body, clocks](detail::StartedChild started) noexcept -> Spawned {
            if (started.parts.child == 0) {
                if constexpr (ChildBodyTakesProof<Body>) {
                    ForkedChild const proof = detail::ChildDoor::make_forked_child();
                    if constexpr (linear::OnceClosure<Body, ForkedChild const&>) {
                        linear::call_once(static_cast<Body&&>(body), proof);
                    } else {
                        ::foundation::linear::call_lent(body, proof);
                    }
                } else if constexpr (linear::OnceClosure<Body>) {
                    linear::call_once(static_cast<Body&&>(body));
                } else {
                    ::foundation::linear::call_lent(body);
                }
                os::detail::exit_child_(0);
            }
            return detail::ChildDoor::make(started, clocks);
        },
        [](os::Errno error) noexcept -> Spawned { return ::foundation::core::err(error); });
}

// Limits the address space of the child that runs the call to its size at the
// call and margin bytes more (the address-space limit).  A map past the limit
// fails, so the allocator of the C library gives a null pointer, and a test of
// a refused allocation takes no memory of the host.  The door gives the error
// of the read of the size or of the system call.  Only a test calls it, and
// only in the body of a child, which holds the proof.  Complexity: one read of
// /proc/self/status and two system calls.
template <class Ctx>
    requires CtxFitsChildProcess<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
limit_address_space(Ctx const& /*test*/, ForkedChild const& /*child*/, ::foundation::core::ByteCount margin) noexcept {
    return ::foundation::os::detail::limit_address_space_(margin);
}

// Lets the child that runs the call read its own files of /proc/self that show its memory, such as
// the page map.  The start of a child makes it not dumpable (the core dump of
// foundation/os/ChildProcess.h), and the kernel then refuses them.  A signal that ends the child
// after the call can write a core dump.  A failure ends the child.  Only a test calls it, and only in
// the body of a child, which holds the proof.  Complexity: one system call.
template <class Ctx>
    requires CtxFitsChildProcess<Ctx>
void permit_own_page_map(Ctx const& /*test*/, ForkedChild const& /*child*/) noexcept {
    ::foundation::os::detail::make_child_dumpable_();
}

// Reads the standard error of the child to its end, and waits for the end
// of the child.  The empty Child names no process, and gives echild with no
// system call.  Complexity: O(n) in the bytes of the output.
[[nodiscard]] inline ::foundation::core::Result<ChildReport, ::foundation::os::Errno> wait(Child&& child) noexcept {
    detail::ChildParts const parts = detail::ChildDoor::take(child);
    if (parts.child <= 0) {
        return ::foundation::core::err(::foundation::os::Errno::echild);
    }
    return detail::collect_child_(parts);
}

// Waits for the end of the child for at most limit, and reads no output
// while the child runs (the wait with a limit).  At the limit, the door ends
// the child with kLimitSignal, and is_ended_at_limit() of the report is true.
// The empty Child gives echild with no system call.
[[nodiscard]] inline ::foundation::core::Result<ChildReport, ::foundation::os::Errno>
wait_within(Child&& child, WaitLimit limit) noexcept {
    detail::ChildParts const parts = detail::ChildDoor::take(child);
    if (parts.child <= 0) {
        return ::foundation::core::err(::foundation::os::Errno::echild);
    }
    return detail::collect_child_within_(detail::ChildDoor::clocks_of(child), parts, limit);
}

// Starts a child process that the calling thread traces, and that runs body
// and then ends with the exit code 0 (the traced child).  memory tells what
// the tracer can read.  The parent gets the TracedChild, or the error of the
// pipe, of the fork or of the trace.  The body runs only in the child, and it
// may use only what is safe after a fork.  A closure that the caller gives up
// goes to the once door, and a lent body or a function gets one call in place
// (the child door).
template <eff::IsCtx Ctx, typename Body>
    requires CtxFitsChildProcess<Ctx> && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::ptrace, Ctx>
          && ::fixy::time::CtxAdmitsClockWait<Ctx> && ChildBodyTakesNothing<Body>
[[nodiscard]] ::foundation::core::Result<TracedChild, ::foundation::os::Errno>
spawn_traced_child(Ctx const& test, TracedMemory memory, Body&& body) noexcept {
    namespace os = ::foundation::os;
    using Spawned = ::foundation::core::Result<TracedChild, os::Errno>;
    detail::PtraceKey const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::ptrace>(test);
    ::fixy::time::ClockWaitKeys const clocks{
        .read = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::clock_gettime>(test),
        .sleep = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::clock_nanosleep>(test)};
    return detail::start_held_child_().match(
        [&body, memory, key, clocks](detail::StartedChild started) noexcept -> Spawned {
            if (started.parts.child == 0) {
                detail::enter_trace_(key, memory);
                if constexpr (::foundation::linear::OnceClosure<Body>) {
                    ::foundation::linear::call_once(static_cast<Body&&>(body));
                } else {
                    ::foundation::linear::call_lent(body);
                }
                os::detail::exit_child_(0);
            }
            return detail::attach_tracer_(key, clocks, started);
        },
        [](os::Errno error) noexcept -> Spawned { return ::foundation::core::err(error); });
}

// Runs the traced child to its end for at most limit, and delivers each of
// its signals other than a stop signal (the traced child).  The empty
// TracedChild gives echild with no system call.
[[nodiscard]] inline ::foundation::core::Result<ChildReport, ::foundation::os::Errno>
wait_within(TracedChild&& child, WaitLimit limit) noexcept {
    detail::ChildParts const parts = detail::ChildDoor::take(child);
    if (parts.child <= 0) {
        return ::foundation::core::err(::foundation::os::Errno::echild);
    }
    detail::TraceRun run = detail::begin_trace_(detail::ChildDoor::key_of(child), detail::ChildDoor::clocks_of(child),
                                                parts, detail::TraceStops::signals_only, limit);
    while (detail::next_syscall_stop_(run).is_some()) {}
    return detail::end_trace_(run);
}

// Runs the traced child to its end for at most limit, as wait_within does,
// and stops it at each entry and each exit of a system call.  visit gets each
// stop, while the child stays in it.  A visit that gives an os::Visit ends the
// child with Visit::stop, and the system call of an entry stop then does not
// run.  The empty TracedChild gives echild with no system call.  The run calls
// visit for each stop with no consume, so visit holds no linear value by value.
// Each stop ends with its call, so visit stores no borrow of it outside the call and
// keeps none for the next one (RepeatGates of foundation/core/DoorGates.h).
// Complexity: two stops for each system call of the child.
template <typename Visitor>
    requires ::foundation::linear::LentCall<Visitor&, SyscallStop const&>
          && ::foundation::core::RepeatGates<Visitor, SyscallStop const&>
[[nodiscard]] ::foundation::core::Result<ChildReport, ::foundation::os::Errno>
trace_within(TracedChild&& child, WaitLimit limit, Visitor&& visit) noexcept {
    ::foundation::core::repeat_body_t<Visitor, SyscallStop const&>& take_stop = visit;
    detail::ChildParts const parts = detail::ChildDoor::take(child);
    if (parts.child <= 0) {
        return ::foundation::core::err(::foundation::os::Errno::echild);
    }
    detail::TraceRun run = detail::begin_trace_(detail::ChildDoor::key_of(child), detail::ChildDoor::clocks_of(child),
                                                parts, detail::TraceStops::system_calls, limit);
    using ::foundation::os::Visit;
    Visit answer = Visit::proceed;
    while (answer == Visit::proceed) {
        ::foundation::core::Option<SyscallStop> stop = detail::next_syscall_stop_(run);
        if (stop.is_none()) {
            break;
        }
        stop.match(
            [&take_stop, &answer](SyscallStop const& seen) noexcept {
                if constexpr (::foundation::linear::LentCallTo<Visit, Visitor&, SyscallStop const&>) {
                    answer = ::foundation::linear::call_lent(take_stop, seen);
                } else {
                    ::foundation::linear::call_lent(take_stop, seen);
                }
            },
            [] noexcept {});
    }
    // The end of a run that did not finish ends the child with SIGKILL.
    return detail::end_trace_(run);
}

// A visit that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).  The
// overload tests no call, as the twin of call_lent does.
template <typename Visit>
    requires ::foundation::core::LinearBody<Visit>
void trace_within(TracedChild&& child, WaitLimit limit, Visit&& visit) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A visit that can store a borrow of a stop outside its call binds to this overload, so
// the refusal gives its reason.
template <typename Visit>
    requires ::foundation::linear::LentCall<Visit&, SyscallStop const&>
              && ::foundation::core::StoringRepeatBody<Visit, SyscallStop const&>
void trace_within(TracedChild&& child, WaitLimit limit, Visit&& visit) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// Ends the calling process with code (the child door).  No exit hook and no
// static destructor runs, so a child ends with no effect on the state that it
// shares with its parent, such as a file that the parent opened.
template <eff::IsCtx Ctx>
    requires CtxFitsChildProcess<Ctx>
[[noreturn]] inline void exit_now(Ctx const& /*test*/, std::uint8_t code) noexcept {
    ::foundation::os::detail::exit_child_(code);
}

// The path of a program: an absolute path that the sanitizer of
// fixy/os/Path.h checked (the start of a program).
using ProgramPath = ::fixy::AbsolutePath;

using ::foundation::os::DescriptorClose;
using ::foundation::os::kProgramTextBytes;
using ::foundation::os::kProgramTexts;
using ::foundation::os::ProgramStartError;
using ::foundation::os::ProgramStartStep;
using ::foundation::os::ProgramTextError;

// The arguments of a program after its path, at most kProgramTexts of them
// with at most kProgramTextBytes characters (the start of a program).  An
// append refuses a text with a zero, and an append that fails leaves the list
// as it was.
class ProgramArguments {
public:
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ProgramTextError>
    append(::foundation::core::TextView argument) noexcept {
        return texts_.append(argument);
    }

    [[nodiscard]] std::size_t size() const noexcept { return texts_.size(); }

    // The argument at index, or no value at or past size().
    [[nodiscard]] ::foundation::core::Option<::foundation::core::TextView> argument(std::size_t index) const& noexcept {
        return texts_.text(index);
    }
    void argument(std::size_t index) const&& = delete("the argument of a temporary list ends with the full expression");

private:
    friend struct detail::ChildDoor;

    ::foundation::os::ProgramTexts texts_{};
};

// The largest count of the characters of the name of an entry of the
// environment of a program.
inline constexpr std::size_t kEnvironmentNameBytes = 64;

// True when text is a name of an entry of an environment: one character up
// to kEnvironmentNameBytes characters, each a letter, a digit or '_', and the
// first no digit.  So a name holds no '=' and no zero.  Complexity: linear in
// the size of the text.
[[nodiscard]] constexpr bool is_environment_name(::foundation::core::TextView text) noexcept {
    if (text.size() == 0 || text.size() > kEnvironmentNameBytes) return false;
    bool is_first = true;
    for (char const character : text) {
        bool const is_letter =
            (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') || character == '_';
        bool const is_digit = character >= '0' && character <= '9';
        if (!is_letter && (is_first || !is_digit)) return false;
        is_first = false;
    }
    return true;
}

// The name of an entry of the environment of a program (is_environment_name).
// A literal builds one at compile time, and check_environment_name builds one
// from a text at run time.
class EnvironmentName {
public:
    template <std::size_t Length>
        requires(Length - 1 <= kEnvironmentNameBytes)
    consteval explicit EnvironmentName(char const (&literal)[Length]) noexcept : characters_{literal} {
        if (!is_environment_name(characters_.view())) {
            ::foundation::core::fatal("an environment name holds letters, digits and '_', and starts with no digit");
        }
    }

    [[nodiscard]] constexpr ::foundation::core::TextView text() const& noexcept { return characters_.view(); }
    void text() const&& = delete("the text of a temporary name ends with the full expression");

private:
    constexpr explicit EnvironmentName(::foundation::core::FixedText<kEnvironmentNameBytes> const& characters) noexcept
        : characters_{characters} {}

    friend struct detail::ChildDoor;

    ::foundation::core::FixedText<kEnvironmentNameBytes> characters_{};
};

template <std::size_t Capacity>
constexpr EnvironmentName
detail::ChildDoor::make_name(::foundation::core::FixedText<Capacity> const& characters) noexcept {
    return EnvironmentName{characters};
}

// The name of text, or no value for a text that is no name
// (is_environment_name).  Complexity: linear in the size of the text.
[[nodiscard]] constexpr ::foundation::core::Option<EnvironmentName>
check_environment_name(::foundation::core::TextView text) noexcept {
    if (!is_environment_name(text)) return ::foundation::core::none;
    ::foundation::core::FixedText<kEnvironmentNameBytes> characters{};
    characters.append(text).expect("a name fits kEnvironmentNameBytes characters");
    return ::foundation::core::Option<EnvironmentName>::some(detail::ChildDoor::make_name(characters));
}

// The reason that a ProgramEnvironment refuses an entry.
enum class EnvironmentError : std::uint8_t {
    // The value holds a zero, which would end the entry early in the exec.
    holds_zero,
    // The environment holds kProgramTexts entries.
    too_many_entries,
    // The characters of the entries pass kProgramTextBytes.
    too_many_bytes,
    // The environment holds an entry of the name.
    second_entry,
};

// The environment of a program: at most kProgramTexts entries NAME=VALUE
// with at most kProgramTextBytes characters, and one entry for each name (the
// start of a program).  No entry comes from the environment of the parent.
// A set that fails leaves the environment as it was.
class ProgramEnvironment {
public:
    // Puts the entry name=value.  Complexity: linear in the characters of the
    // environment.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, EnvironmentError>
    set(EnvironmentName const& name, ::foundation::core::TextView value) noexcept {
        if (value_of(name).is_some()) return ::foundation::core::err(EnvironmentError::second_entry);
        return texts_.append(name.text(), ::foundation::core::TextView{"="}, value)
            .map_err([](ProgramTextError error) noexcept {
                if (error == ProgramTextError::holds_zero) return EnvironmentError::holds_zero;
                if (error == ProgramTextError::too_many_texts) return EnvironmentError::too_many_entries;
                return EnvironmentError::too_many_bytes;
            });
    }

    // The value of the entry of name, or no value when the environment holds
    // no such entry.  Complexity: linear in the characters of the
    // environment.
    [[nodiscard]] ::foundation::core::Option<::foundation::core::TextView>
    value_of(EnvironmentName const& name) const& noexcept {
        ::foundation::core::TextView const wanted = name.text();
        for (std::size_t index = 0; index < texts_.size(); ++index) {
            ::foundation::core::TextView const entry = texts_.text(index).expect("the index is below the count");
            // A name holds no '=', so the first '=' of an entry ends its name.
            std::size_t const equals = ::foundation::core::find(entry, '=').value_or(entry.size());
            if (equals == wanted.size() && ::foundation::core::starts_with(entry, wanted)) {
                std::size_t const start = equals + 1;
                return ::foundation::core::Option<::foundation::core::TextView>::some(
                    entry.window(start, entry.size() - start).expect("the value is in the entry"));
            }
        }
        return ::foundation::core::none;
    }
    void value_of(EnvironmentName const& name) const&& = delete("the value of a temporary environment dangles");

    [[nodiscard]] std::size_t size() const noexcept { return texts_.size(); }

private:
    friend struct detail::ChildDoor;

    ::foundation::os::ProgramTexts texts_{};
};

// The gate of the start of a program: the row of execve, and the clock wait of
// wait_program_within.  execve is in the family ProcessControl, which also
// holds clone, the call that the fork of the C library makes.  Its row holds
// IO and Block, and each raw call of the start is on its family or below it.
template <typename Ctx>
concept CtxFitsProgramStart =
    eff::IsCtx<Ctx> && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::execve, Ctx>
    && ::fixy::time::CtxAdmitsClockWait<Ctx>;

// Starts the program at path with arguments after its path and with
// environment, and gives the ProgramChild, or the step that failed with its
// errno (the start of a program).  The standard input of the program is the
// null device beneath the dev root of roots.  close tells how the child
// closes its descriptors from 3 up.  Complexity: the steps of one fork and
// one exec, and with DescriptorClose::each_descriptor one close for each
// descriptor below the soft limit of open files.
template <eff::IsCtx Ctx>
    requires CtxFitsProgramStart<Ctx>
[[nodiscard]] ::foundation::core::Result<ProgramChild, ProgramStartError>
start_program(Ctx const& ctx, ::foundation::os::RootSetRef const& roots, ProgramPath const& path,
              ProgramArguments const& arguments, ProgramEnvironment const& environment,
              DescriptorClose close = DescriptorClose::by_kernel) noexcept {
    namespace sc = ::fixy::atom::syscall;
    ::foundation::os::ProgramStartKeys const keys{
        .pipe = ::fixy::granted_call(::fixy::mint_grant_key<sc::SyscallId::pipe2>(ctx)),
        .io = eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
        .block = eff::extract_bare_from_ctx<eff::Effect::Block>(ctx),
        .duplicate = ::fixy::granted_call(::fixy::mint_grant_key<sc::SyscallId::dup3>(ctx)),
        .close_range = ::fixy::granted_call(::fixy::mint_grant_key<sc::SyscallId::close_range>(ctx)),
        .close = ::fixy::granted_call(::fixy::mint_grant_key<sc::SyscallId::close>(ctx)),
        .limit = ::fixy::granted_call(::fixy::mint_grant_key<sc::SyscallId::getrlimit>(ctx)),
        .execute = ::fixy::granted_call(::fixy::mint_grant_key<sc::SyscallId::execve>(ctx)),
        .write = ::fixy::granted_call(::fixy::mint_grant_key<sc::SyscallId::write>(ctx)),
        .read = ::fixy::granted_call(::fixy::mint_grant_key<sc::SyscallId::read>(ctx)),
    };
    ::fixy::time::ClockWaitKeys const clocks{.read = ::fixy::mint_grant_key<sc::SyscallId::clock_gettime>(ctx),
                                             .sleep = ::fixy::mint_grant_key<sc::SyscallId::clock_nanosleep>(ctx)};
    // The child takes the mask of this thread at the fork, and the start returns after it.
    [[maybe_unused]] ::fixy::thread::WideMaskScope const cpus_of_the_program{};
    return detail::ChildDoor::start_program(keys, roots, path.value().c_text().c_text(), arguments, environment, close)
        .map([clocks](detail::StartedChild started) noexcept {
            return detail::ChildDoor::make_program(started, clocks);
        });
}

// Reads the output of the program to its end, waits for its end, and gives
// its report (the start of a program).  The empty ProgramChild gives echild
// with no system call.  Complexity: O(n) in the bytes of the output.
[[nodiscard]] inline ::foundation::core::Result<ChildReport, ::foundation::os::Errno>
wait_program(ProgramChild&& child) noexcept {
    detail::ChildParts const parts = detail::ChildDoor::take(std::move(child));
    if (parts.child <= 0) {
        return ::foundation::core::err(::foundation::os::Errno::echild);
    }
    return detail::collect_child_(parts);
}

// Waits for the end of the program for at most limit, and ends it with
// kLimitSignal at the limit (the wait with a limit).  The empty
// ProgramChild gives echild with no system call.
[[nodiscard]] inline ::foundation::core::Result<ChildReport, ::foundation::os::Errno>
wait_program_within(ProgramChild&& child, WaitLimit limit) noexcept {
    ::fixy::time::ClockWaitKeys const clocks = detail::ChildDoor::clocks_of(child);
    detail::ChildParts const parts = detail::ChildDoor::take(std::move(child));
    if (parts.child <= 0) {
        return ::foundation::core::err(::foundation::os::Errno::echild);
    }
    return detail::collect_child_within_(clocks, parts, limit);
}

// Ends the program with SIGKILL, reads its output to its end, waits for its
// end, and gives its report.  The empty ProgramChild gives echild with no
// system call.
[[nodiscard]] inline ::foundation::core::Result<ChildReport, ::foundation::os::Errno>
stop_program(ProgramChild&& child) noexcept {
    detail::ChildParts const parts = detail::ChildDoor::take(std::move(child));
    if (parts.child <= 0) {
        return ::foundation::core::err(::foundation::os::Errno::echild);
    }
    return detail::stop_program_(parts);
}

}  // namespace fixy::process

// The one specialization of the grant of the key of the main thread
// (MainThreadKeyGrant of foundation/effects/Effect.h).  The home row of
// utils/rule-table.txt names this header as its one home.  Its member is
// private, and its two friends test the calling thread before they take a
// key: claim_main_init_context above, and the door of a test below, which
// check::on_main_thread of fixy/check/Check.h calls.  No object of the class
// exists.
template <>
struct foundation::effects::MainThreadKeyGrant<::fixy::process::detail::MainThreadGrant> final
    : ::foundation::NoObject<MainThreadKeyGrant<::fixy::process::detail::MainThreadGrant>> {
private:
    friend auto ::fixy::process::claim_main_init_context() noexcept
        -> ::foundation::effects::ctx_cap::OnThread<::foundation::effects::Init, ::foundation::effects::main_thread>;
    friend struct ::fixy::process::detail::TestMainThreadDoor;

    [[nodiscard]] static constexpr MainThreadKey make_() noexcept { return MainThreadKey{}; }
};

namespace fixy::process {

inline auto claim_main_init_context() noexcept -> eff::ctx_cap::OnThread<eff::Init, eff::main_thread> {
    CRUCIBLE_FATAL_INVARIANT(::fixy::process::is_process_main_thread());
    return eff::host::InitOwner::mint_init_context<eff::main_thread>(
        eff::MainThreadKeyGrant<detail::MainThreadGrant>::make_());
}

}  // namespace fixy::process

// The door of a test to the key of the main thread.  The door takes a context
// that owns the Test capability, which only the testing door of
// foundation/effects/Effect.h mints, so a unit that ships takes no key here.
// The call ends the process when the calling thread is not the main thread.
struct fixy::process::detail::TestMainThreadDoor final
    : ::foundation::NoObject<::fixy::process::detail::TestMainThreadDoor> {
    template <::fixy::process::CtxFitsChildProcess Test>
    [[nodiscard]] static ::foundation::effects::MainThreadKey key(Test const& /*test*/) noexcept {
        CRUCIBLE_FATAL_INVARIANT(::fixy::process::is_process_main_thread());
        return ::foundation::effects::MainThreadKeyGrant<::fixy::process::detail::MainThreadGrant>::make_();
    }
};
