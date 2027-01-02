#pragma once

// The raw system call primitive of the base.
//
// Primitive
//   raw_syscall issues one system call that the enumeration Syscall names,
//   with at most six argument words.  It takes the key of the call
//   (SyscallKey), and the number of the call comes from the key.  The one
//   form with no key is the private member of detail::PrimitiveDoor, whose
//   one friend is raw_syscall.  It returns the raw signed word of the
//   kernel: a value, or the error number E as the word -E, with E from 1 to
//   4095.  The door file src/foundation/os/Syscall.cpp holds the one
//   instruction of each architecture, syscall on x86_64 and svc #0 on
//   aarch64.  It takes the number of each call from <asm/unistd.h>, so an
//   enumerator names a call and not a number, and one enumerator means one
//   call on the two architectures.  A door of include/foundation/os reads
//   the word into a Result of the base (foundation/os/Errno.h).
//
//   An argument word can be an address that the kernel reads or writes, so
//   the primitive is not safe.  Only a door issues it, and the door gives a
//   safe operation.  An owner row of the rule syscalls in
//   utils/rule-table.txt admits a call of raw_syscall only in the door
//   directories: include/foundation/os, src/foundation/os, include/fixy/os
//   and src/fixy/os.  Each call is also the kind raw-syscall of that rule,
//   and the ledger of the rule gives the capability claim of each call.
//
//   The deny rows of the rule table hold each system call that the base does
//   not issue raw, because the C library owns its state: the signal calls, the
//   thread and process starts, the thread and TLS state, the credentials, the
//   program break and the exits.  The enumeration names none of them: the
//   check file of this header refuses an enumerator with the name of one, so
//   no door of raw_syscall issues one.  The rule syscalls refuses a call of
//   syscall() with the number of one (denied-syscall).  The one stated
//   exception is the door file src/foundation/os/Syscall.cpp, which issues
//   such calls with no enumerator for three floors:
//     - the block of SIGPIPE of foundation/os/PipeSignal.h, which issues
//       rt_sigprocmask and rt_sigtimedwait with a set that holds only SIGPIPE
//     - the signal door of foundation/os/SignalWords.h, which issues
//       rt_sigaction, rt_sigprocmask, sigaltstack, tgkill, kill, and the
//       exit_group after the trap of the abort door, only with a SignalKey
//     - the exit of the child door (detail::ChildExitDoor below), which
//       issues exit_group only for the source of the keys of the child door.
//
// Sanitizers
//   ThreadSanitizer delivers a signal only inside a call that it intercepts,
//   or inside a call that it knows to block.  A raw call that can block
//   (can_block) is out of its sight, and no handler of a signal then runs
//   while the call waits.  So in a build with ThreadSanitizer, the primitive
//   tells the sanitizer of each such call, in one of these forms:
//     - read, write and wait4 go to the function of the C library in
//       src/foundation/os/Intercepted.cpp, which the sanitizer intercepts
//       and marks as a blocking call
//     - futex stays raw, between the two system call hooks of the sanitizer
//       for futex.  The C library has no function for futex.  The hooks
//       mark the thread as in a blocking call, so a handler runs at once.
//       The route also tells the sanitizer that a wake publishes the writes
//       of the thread, and that a wait that ended with no error sees them.
//     - clock_nanosleep stays raw (the owner decision of 2026-11-14).  The
//       sanitizer does not intercept the function of the C library.  The
//       hooks of clock_nanosleep check the read of the deadline and the
//       write of the time that remains, and they mark no blocking call.  The
//       hook pair of futex is the one public pair that marks a blocking
//       call, and its two hooks read no word.  So the sleep goes between the
//       blocking marks of the futex hooks, inside the hooks of
//       clock_nanosleep.
//     - io_uring_enter and epoll_pwait stay raw, between the same blocking marks.
//       The sanitizer has no hook that marks either one as a blocking call.
//   The sanitizer keeps a shadow of each address that a thread reads or
//   writes, and a raw unmap that it does not see leaves the shadow of the
//   range for the next map of the same range.  Only its interceptors of mmap
//   and munmap reset the shadow, and the system call hooks of the two calls
//   are empty.  So mmap and munmap go to the functions of the C library in
//   src/foundation/os/Intercepted.cpp (the owner decision of 2026-11-14).
//   AddressSanitizer has the same need: a raw unmap leaves the poison of the
//   range for the next map, and an unpoison of a range writes one byte of
//   shadow for each 8 bytes, 128 GiB for a range of 1 TiB.  Its interceptor of
//   munmap resets a large range with a new map of the shadow pages, and it
//   touches no page.  So in a build with AddressSanitizer too, mmap and munmap
//   go to the functions of the C library (the decision of 2026-11-20).
//   mprotect and madvise change no state of the sanitizer, and they stay raw.
//   Each of the two sanitizers keeps the name of each thread for its reports,
//   and only its interceptors of prctl and pthread_setname_np take the name.
//   So in a build with one of the two, a prctl with the option PR_SET_NAME
//   goes to prctl of the C library in src/foundation/os/Intercepted.cpp, and
//   each other option of prctl stays raw.
//   The sanitizer also keeps a state for each descriptor number, and a raw
//   close that it does not see leaves that state for the next descriptor
//   with the same number.  So close, openat and openat2 stay raw, between
//   the system call hooks of the sanitizer for each call.  The hook of close
//   checks the close against the uses of the descriptor in other threads,
//   and then it clears the state.  The hooks of the two opens check the read
//   of the path.  The sanitizer intercepts neither open of the *at family,
//   and no hook gives the state of a new descriptor.
//   The exit of the child door (detail::ChildExitDoor) goes to _exit of the
//   C library in src/foundation/os/Intercepted.cpp.  The interceptor of the
//   sanitizer runs its exit steps there: it waits for a report of another
//   thread, reports each thread that no one joined, gives its exit code
//   after a report, and flushes stdout and stderr.  A raw exit_group skips
//   each step.  AddressSanitizer intercepts _exit too, but its interceptor
//   changes only the exit code, and only after a leak check that a caller
//   ran before the exit.  No door runs such a check, so the exit stays raw
//   in a build with AddressSanitizer.
//   Each other build and each other call takes the raw path.  This is rule
//   R18 of misc/01_10_2026_quarantine.md.
//
// This header is in the floor layer F0_os of the rule table, below the
// families of foundation/core, so the Report family and each door can use it.
// It names no type of the C library or of the kernel.  Of the base it names
// only the seal of foundation/ByteSeal.h and NoObject of
// foundation/NoObject.h, of the layer below it.
// foundation/os/KernelFloor.h gives the release of the kernel that the raw
// calls need, and the start-up check of it.

#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>

#include <cstdint>
#include <type_traits>

namespace foundation::os {

// The system calls that a door of the base issues raw.  An enumerator names a
// call, and the door file gives its number on the architecture of the build.
// A call joins the enumeration only when a door issues it.
enum class Syscall : std::uint8_t {
    read,
    write,
    openat,
    close,
    uname,
    getdents64,
    sched_getaffinity,
    futex,
    mmap,
    mprotect,
    munmap,
    fsync,
    fdatasync,
    fstat,
    renameat,
    renameat2,
    unlinkat,
    mkdirat,
    newfstatat,
    madvise,
    mincore,
    sendfile,
    copy_file_range,
    io_uring_setup,
    ioctl,
    sched_setaffinity,
    sched_setscheduler,
    sched_setattr,
    setpriority,
    mbind,
    move_pages,
    get_mempolicy,
    set_mempolicy,
    getpid,
    setsockopt,
    getsockopt,
    bind,
    sendto,
    recvfrom,
    recvmsg,
    sched_getattr,
    mlock,
    mlock2,
    munlock,
    prctl,
    gettid,
    perf_event_open,
    // The calls of a BPF object of the bpf door (fixy/os/Bpf.h): the make of a
    // map, of a type record and of a program, the read and the write of a map,
    // and the attach and the run of a program.
    bpf,
    openat2,
    socket,
    pipe2,
    dup3,
    clock_gettime,
    clock_nanosleep,
    ptrace,
    // pread64: a read at an offset of a file, which does not move the offset
    // of the descriptor.
    pread,
    ftruncate,
    // The grow of a map of the page source door (foundation/os/PageSource.h),
    // which moves page table entries and copies no byte.
    mremap,
    // The node of the CPU of the calling thread, for the page source door.
    getcpu,
    // The probe of a process of the process door (fixy/os/Process.h): a
    // descriptor of the process, which the door closes at once.
    pidfd_open,
    // A descriptor of the file of a number in another table of the process, which the
    // door of the process paths takes for a thread with a table of its own
    // (foundation/os/ProcessPath.h).
    pidfd_getfd,
    // The effective user id of the process, which owns each file that the
    // process makes, for the sweep of the file door (fixy/os/Fs.h).
    geteuid,
    // The three calls of the sealed memory of the file door (fixy/os/Fs.h): a
    // file of memory with no name, the pages of each byte of it, and its
    // seals.
    memfd_create,
    fallocate,
    fcntl,
    // The type of the file of an opened descriptor, which the door of an open
    // reads (the opened descriptor of fixy/os/Fd.h).
    statx,
    // The two connected ends of a stream socket of the local domain, which the
    // pair door of fixy/os/Socket.h opens.
    socketpair,
    // The end of the write direction of a stream socket, which the write half
    // of fixy/os/Socket.h makes before its close, so the peer sees the end of
    // the stream while the read half lives.
    shutdown,
    // The read and the set of the limit of the address space of the process,
    // which the limit door of the child door (foundation/os/ChildProcess.h)
    // makes in a child of a test.
    getrlimit,
    setrlimit,
    // The link of a file with no name to an entry of a directory, which the
    // commit of a durable file of fixy/os/Fs.h makes.
    linkat,
    // The two calls of the child of the start of a program of the child door
    // (foundation/os/ChildProcess.h): the close of each descriptor of a range,
    // and the exec of the program.
    close_range,
    execve,
    // The type of the file system of a descriptor, which the locked map door
    // of fixy/os/LockedMmap.h reads to refuse a file of hugetlbfs.
    fstatfs,
    // The barrier on each running thread of the process, which the barrier
    // of the process of foundation/os/ProcessBarrier.h issues.
    membarrier,
    // The yield of the CPU of the calling thread, which the join of the
    // thread door of fixy/os/ThreadTasks.h issues between two tries of the
    // end of a thread.
    sched_yield,
    // The memory and the swap of the host, which the page source door of
    // foundation/os/PageSource.h reads for a take that the kernel refused.
    sysinfo,
    // The wait for the end or the stop of a child, which the child door of
    // foundation/os/ChildProcess.h issues with no record of the use of the
    // child.
    wait4,
    // The advice of many ranges of the calling process in one call, with which
    // the page source door of foundation/os/PageSource.h gives their frames back.
    process_madvise,
    // The owner and the group, and the permission bits, of the file of a
    // descriptor, which set_file_rights of fixy/os/Fs.h gives a file.
    fchown,
    fchmod,
    // The lock of the open file of a directory, which mint_directory_lock of
    // fixy/os/DirectoryLock.h takes and the end of its owner gives back.  The door
    // passes LOCK_NB with each lock, so no call waits for another owner.
    flock,
    // The counts of the page faults of the process, which read_page_faults of
    // fixy/os/ProcessUsage.h reads.
    getrusage,
    // The submit of the queued requests of a ring of io_uring and the wait for
    // the end of a request, which the ring door of fixy/os/Io.h makes in one
    // call.
    io_uring_enter,
    // A set of descriptors in the kernel, a change of the set, and the wait for an
    // event of one of them or for a time, which the sleep on event files of
    // foundation/os/EventFiles.h makes.  The wait registers no descriptor again, so it
    // costs about as much as a wait on a futex.
    epoll_create1,
    epoll_ctl,
    epoll_pwait,
    // The question if the process has one thread, which the barrier of the process of
    // foundation/os/ProcessBarrier.h asks before its registration.  Its one word is
    // kUnshareThread of foundation/os/SchedWords.h, with which the call changes nothing.
    unshare,
};

// True when the call can wait for a long time: for another thread or process
// with no bound, for example a read of an empty pipe, a write to a full one,
// a futex wait or a wait4 for a child, for a device, as io_uring_enter does, or
// to a deadline, as clock_nanosleep and epoll_pwait do.  In a build
// with ThreadSanitizer, the primitive tells the sanitizer of such a call (the
// sanitizers).  A clock_gettime does not wait.  An ioctl waits only for a
// request that waits, and the doors of fixy/os/Fd.h and fixy/os/Socket.h send
// only a request that the kernel answers at once.  The socket door of
// fixy/os/Socket.h passes MSG_DONTWAIT to each sendto, recvfrom and recvmsg,
// so none of them waits.
[[nodiscard]] constexpr bool can_block(Syscall call) noexcept {
    return call == Syscall::read || call == Syscall::write || call == Syscall::futex || call == Syscall::clock_nanosleep
        || call == Syscall::wait4 || call == Syscall::io_uring_enter || call == Syscall::epoll_pwait;
}

// One argument word of a system call: an integer, or the address of memory
// that the call reads or writes.  A signed integer keeps its sign in the
// word, as the kernel reads an int argument such as AT_FDCWD.
class Word final {
public:
    constexpr Word() noexcept = default;

    template <class Integer>
        requires std::is_integral_v<Integer> && (!std::is_same_v<Integer, bool>)
    constexpr Word(Integer value) noexcept : bits_{static_cast<std::uint64_t>(value)} {}

    Word(void const* address) noexcept : bits_{__builtin_bit_cast(std::uint64_t, address)} {}

    [[nodiscard]] constexpr std::uint64_t bits() const noexcept { return bits_; }

private:
    std::uint64_t bits_ = 0;
};

// The grant of keys of fixy (the grant of a system call key).  This layer
// names no type of fixy, so the template has no definition here.  Its one
// specialization is in fixy/os/GrantKey.h.  An owner row of the rule home in
// utils/rule-table.txt names that header as its one home, so the ledger of
// the rule refuses a specialization in each other file.
template <class Grant>
struct SyscallKeyGrant;

namespace detail {

// The sources of the keys of the door files of src/foundation/os, which run
// with no context: the pages, the child door, the guarded region, the file
// and directory doors, the door of the paths of the process, the root set,
// the report of the primitive, the report sink, the wake word, the vDSO door,
// the door of the auxiliary vector, the barrier of the process, the mark of the
// place of a move, the end of a range and the sleep on event files.  Each one is
// defined only in its own door file.
class PageSourceKey;
class ChildProcessKey;
class GuardedRegionKey;
class FileDoorKey;
class DirectoryDoorKey;
class ProcessPathDoorKey;
class RootSetDoorKey;
class PrimitiveReportKey;
class ReportSinkKey;
class WakeWordKey;
class VdsoDoorKey;
class AuxiliaryDoorKey;
class ProcessBarrierKey;
class PlaceMarkKey;
class RangeEndKey;
class EventFilesKey;

}  // namespace detail

// The key of the system call S (the system call key).  raw_syscall takes the
// key, and the number of the call comes from the key.  The constructor is
// private.  Its friends are the grant of fixy, whose mints take a key from a
// context or a grant set, and the sources of the door files of this layer.
template <Syscall S>
class SyscallKey final {
public:
    static constexpr Syscall call = S;

private:
    constexpr SyscallKey() noexcept = default;

    template <class Grant>
    friend struct SyscallKeyGrant;
    friend class detail::PageSourceKey;
    friend class detail::ChildProcessKey;
    friend class detail::GuardedRegionKey;
    friend class detail::FileDoorKey;
    friend class detail::DirectoryDoorKey;
    friend class detail::ProcessPathDoorKey;
    friend class detail::RootSetDoorKey;
    friend class detail::PrimitiveReportKey;
    friend class detail::ReportSinkKey;
    friend class detail::WakeWordKey;
    friend class detail::VdsoDoorKey;
    friend class detail::AuxiliaryDoorKey;
    friend class detail::ProcessBarrierKey;
    friend class detail::PlaceMarkKey;
    friend class detail::RangeEndKey;
    friend class detail::EventFilesKey;

    // A copy of bytes builds no key (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Issues the system call of the key (the primitive), and returns the raw
// signed word of the kernel.  The words that the call does not read can stay
// empty.  The number of the call comes from the key, so each call of the
// primitive names its call in the type of its key.
template <Syscall S>
[[nodiscard]] long raw_syscall(SyscallKey<S> key, Word first = {}, Word second = {}, Word third = {}, Word fourth = {},
                               Word fifth = {}, Word sixth = {}) noexcept;

namespace detail {

// The door of the primitive.  Its member issues a system call by its
// enumerator, and its one friend is raw_syscall above, so only a key reaches
// the kernel.  The member is defined in src/foundation/os/Syscall.cpp.  No
// object of the class exists.
class PrimitiveDoor final : ::foundation::NoObject<PrimitiveDoor> {
    template <Syscall S>
    friend long ::foundation::os::raw_syscall(SyscallKey<S> key, Word first, Word second, Word third, Word fourth,
                                              Word fifth, Word sixth) noexcept;

    [[nodiscard]] static long issue_(Syscall call, Word first, Word second, Word third, Word fourth, Word fifth,
                                     Word sixth) noexcept;
};

// The door of the exit of a child of the child door
// (foundation/os/ChildProcess.h).  Its member ends the calling process with
// code, with no run of an exit hook, of a static destructor or of a flush of
// the C library.  Its one friend is the source of the keys of the child
// door, which is defined only in src/foundation/os/ChildProcess.cpp.  The
// member issues exit_group with no enumerator, the stated exception of the
// deny row of the exits, and a build with ThreadSanitizer goes to _exit of
// the C library (the sanitizers).  The member is defined in
// src/foundation/os/Syscall.cpp.  No object of the class exists.
class ChildExitDoor final : ::foundation::NoObject<ChildExitDoor> {
    friend class ChildProcessKey;

    [[noreturn]] static void exit_(std::uint8_t code) noexcept;
};

}  // namespace detail

template <Syscall S>
long raw_syscall(SyscallKey<S> /*key*/, Word first, Word second, Word third, Word fourth, Word fifth,
                 Word sixth) noexcept {
    return detail::PrimitiveDoor::issue_(S, first, second, third, fourth, fifth, sixth);
}

}  // namespace foundation::os
