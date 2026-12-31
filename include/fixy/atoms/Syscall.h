#pragma once

// The system-call atoms: which system calls a binding issues.  Every
// atom here engages Axis::SyscallSurface and lifts to the effect row of
// the family its call belongs to.
//
// per<Id> names one call.  family<F> names a whole family, for a site
// that issues several calls of one family and wants to say so once.
//
// ---------------------------------------------------------------------
// The enums live here, and why
//
// foundation has no SyscallFamily lattice.  The atoms need nine families
// and their order, so this header declares them, the way fixy/atoms/Hw.h
// declares the instruction tiers.  A lattice that foundation adds later
// can alias to these, or these to it.  The values are the contract
// either way.
//
// The ordinals of SyscallId are frozen.  The stable identity of an atom
// folds the value of its template argument, and that identity is part
// of a federation cache key.  A new call appends at the next free
// ordinal.  Reusing or reordering one moves every stored key, and
// nothing diagnoses it.
//
// ---------------------------------------------------------------------
// The family of a call is a table
//
// A switch with a default arm would send a call that has no arm to the
// top of the chain, and only a hand-written list of every enumerator
// would notice.  So the family of a call is one row of a table.  The
// check file of this header walks the enumerators of SyscallId by
// reflection and requires each to hold exactly one row.  A new call
// with no row fails the build.
//
// ---------------------------------------------------------------------
// The row of a family
//
// syscall_family_effects_table gives the row of each family.  A mapping
// call lifts to IO and Block, not to IO alone, because a mapping can park
// the caller on page cache pressure or on a remote page fault.
// fixy/atoms/Os.h makes the same decision for its mmap atoms.
//
// syscall_nondet_calls names each call whose result can change from run
// to run with the same inputs, and each such call lifts Nondet.
//
// A family atom names each call of its family and of each family below it
// on the chain.  So its row is the union of the rows of those calls: the
// IO, the Block and the Nondet of each family from the bottom of the chain
// to its own.  A wider family never lifts less than a family below it.

#include <fixy/Atom.h>
#include <fixy/Axis.h>

#include <foundation/effects/Effect.h>
#include <foundation/effects/Lift.h>
#include <foundation/effects/Row.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::atom::syscall {

inline constexpr atom_seal atom_namespace_seal{};

// A chain.  Each family stands for a wider kernel surface than the
// family below it, and the atom of a family names each call below it too.
// The enumerators stand in the order of the chain.  Their ordinals are
// frozen, as the ordinals of SyscallId are, so a new family takes the next
// free ordinal, and family_below_ gives its place on the chain.
enum class SyscallFamily : std::uint8_t {
    NoSyscall = 0,  // no kernel transition at all
    VdsoOnly = 1,  // clock_gettime and getcpu through the vDSO, still no kernel transition
    ReadOnlyState = 2,  // getpid, gettid, uname: reads of process state
    FileMetadataRead = 9,  // fstat, newfstatat, statx: reads of the state of a file, with no change
    FileMutation = 3,  // open, read, write, fsync: the file surface
    MemoryMapping = 4,  // mmap, munmap, mprotect, madvise, mlock
    ThreadSync = 5,  // futex, sched_yield, the scheduler knobs, poll, epoll_wait, the sleeps
    NetworkIo = 6,  // socket, connect, sendmsg, recvmsg
    ProcessControl = 7,  // clone, execve
    Privilege = 8,  // ptrace, capset, prctl, bpf, perf_event_open
};

// The ordinals are frozen.  The head of this file says why.
enum class SyscallId : std::uint16_t {
    clock_gettime = 0,
    clock_getres = 1,
    getcpu_vdso = 2,
    gettimeofday = 3,

    getpid = 4,
    getppid = 5,
    getuid = 6,
    geteuid = 7,
    getgid = 8,
    gettid = 9,
    uname = 10,
    sysinfo = 11,

    open = 12,
    openat = 13,
    close = 14,
    read = 15,
    write = 16,
    pread = 17,
    pwrite = 18,
    fsync = 19,
    fdatasync = 20,

    mmap = 21,
    munmap = 22,
    mprotect = 23,
    madvise = 24,

    futex = 25,
    sched_yield = 26,
    sched_setaffinity = 27,

    socket = 28,
    connect = 29,
    sendmsg = 30,
    recvmsg = 31,

    clone = 32,
    execve = 33,

    ptrace = 34,
    capset = 35,

    sched_setattr = 36,
    mlock2 = 37,
    mlock = 38,
    munlock = 39,
    prctl = 40,

    bpf = 41,
    perf_event_open = 42,

    // The read halves of the two scheduler knobs above.  A hardening
    // pass reads the prior affinity mask and the prior scheduling
    // attributes before it writes new ones.
    sched_getaffinity = 43,
    sched_getattr = 44,

    // The waits on a descriptor, the sleeps, and eventfd, which makes a
    // descriptor for such a wait.  The table below files each one in
    // ThreadSync, so each lifts Block.
    poll = 45,
    epoll_wait = 46,
    eventfd = 47,
    nanosleep = 48,
    clock_nanosleep = 49,

    // The two connected ends of a socket of the local domain.
    socketpair = 50,

    // The residency of the pages of a mapping, which the populate door of
    // fixy/os/Pages.h reads after its advice.
    mincore = 51,

    // The policy and the nice value of the calling thread, which the frame
    // mints of fixy/os/Sched.h set.
    sched_setscheduler = 52,
    setpriority = 53,

    // A descriptor of a process, which the probe of fixy/os/Process.h opens
    // and closes at once.
    pidfd_open = 54,

    // The setup of a ring of io_uring and the two transfers inside the
    // kernel of fixy/os/Io.h.
    io_uring_setup = 55,
    sendfile = 56,
    copy_file_range = 57,

    // The memory policy of a range and of a thread, and the census of the
    // nodes of pages, of fixy/os/NumaPlacement.h.
    mbind = 58,
    move_pages = 59,
    get_mempolicy = 60,
    set_mempolicy = 61,

    // The options, the shutdown, the bind, the send and the receive of a
    // socket of fixy/os/Socket.h, and the control call of a descriptor.
    setsockopt = 62,
    getsockopt = 63,
    shutdown = 64,
    bind = 65,
    sendto = 66,
    recvfrom = 67,
    ioctl = 68,

    // The calls of the file doors of fixy/os/Fs.h and fixy/os/Fd.h: the
    // space of a file, the flags and the seals of a descriptor, the status
    // reads, the size, the links, the sealed memory, the new directories,
    // the opens beneath a directory, the renames and the removes.
    fallocate = 69,
    fcntl = 70,
    fstat = 71,
    ftruncate = 72,
    linkat = 73,
    memfd_create = 74,
    mkdirat = 75,
    newfstatat = 76,
    openat2 = 77,
    renameat = 78,
    renameat2 = 79,
    unlinkat = 80,
    statx = 81,

    // The pipes, the moves of descriptors, the close of a range of
    // descriptors and the read of the limit of open files of the start of a
    // program of fixy/os/Process.h.
    pipe2 = 82,
    dup3 = 83,
    close_range = 84,
    getrlimit = 85,

    // The type of the file system of a descriptor, which the locked map door
    // of fixy/os/LockedMmap.h reads to refuse a file of hugetlbfs.
    fstatfs = 86,

    // The barrier on each running thread of the process, the heavy side of
    // the asymmetric fence of fixy/os/Membarrier.h.
    membarrier = 87,

    // The advice for many ranges of the own process in one call, with which a
    // purge of fixy/os/ChunkPurger.h gives its pages back.
    process_madvise = 88,

    // The owner and the group, and the permission bits, of the file of a
    // descriptor, which set_file_rights of fixy/os/Fs.h sets.
    fchown = 89,
    fchmod = 90,

    // The lock of the open file of a directory, which mint_directory_lock of
    // fixy/os/DirectoryLock.h takes.
    flock = 91,

    // The page faults of the process, which read_page_faults of
    // fixy/os/ProcessUsage.h reads.
    getrusage = 92,

    // The submit of the requests of a ring of io_uring and the wait for their
    // ends, of fixy/os/Io.h.
    io_uring_enter = 93,
};

}  // namespace fixy::atom::syscall

namespace fixy::atom::detail {

namespace sc = ::fixy::atom::syscall;

// One row of the family table: a call and its family.  The byte after the
// family is a named member, so a row has no padding.
struct SyscallFamilyRow final {
    sc::SyscallId call{};
    sc::SyscallFamily family{};
    std::uint8_t reserved = 0;
};

// One row per call.  The check file of this header requires each
// enumerator of SyscallId to hold exactly one row.
inline constexpr SyscallFamilyRow syscall_family_table[] = {
    {sc::SyscallId::clock_gettime, sc::SyscallFamily::VdsoOnly},
    {sc::SyscallId::clock_getres, sc::SyscallFamily::VdsoOnly},
    {sc::SyscallId::getcpu_vdso, sc::SyscallFamily::VdsoOnly},
    {sc::SyscallId::gettimeofday, sc::SyscallFamily::VdsoOnly},

    {sc::SyscallId::getpid, sc::SyscallFamily::ReadOnlyState},
    {sc::SyscallId::getppid, sc::SyscallFamily::ReadOnlyState},
    {sc::SyscallId::getuid, sc::SyscallFamily::ReadOnlyState},
    {sc::SyscallId::geteuid, sc::SyscallFamily::ReadOnlyState},
    {sc::SyscallId::getgid, sc::SyscallFamily::ReadOnlyState},
    {sc::SyscallId::gettid, sc::SyscallFamily::ReadOnlyState},
    {sc::SyscallId::uname, sc::SyscallFamily::ReadOnlyState},
    {sc::SyscallId::sysinfo, sc::SyscallFamily::ReadOnlyState},
    // The probe reads whether a process lives, so the call is a read of the
    // state of the process.
    {sc::SyscallId::pidfd_open, sc::SyscallFamily::ReadOnlyState},
    // The limit of open files is a read of the state of the process.
    {sc::SyscallId::getrlimit, sc::SyscallFamily::ReadOnlyState},
    // So are the counts of what the process used.
    {sc::SyscallId::getrusage, sc::SyscallFamily::ReadOnlyState},

    // A status read of a file changes nothing, but a walk of a path can wait
    // on the disk.
    {sc::SyscallId::fstat, sc::SyscallFamily::FileMetadataRead},
    {sc::SyscallId::newfstatat, sc::SyscallFamily::FileMetadataRead},
    {sc::SyscallId::statx, sc::SyscallFamily::FileMetadataRead},
    // The type of a file system is a status read of the file of a descriptor.
    {sc::SyscallId::fstatfs, sc::SyscallFamily::FileMetadataRead},

    {sc::SyscallId::open, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::openat, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::close, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::read, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::write, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::pread, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::pwrite, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::fsync, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::fdatasync, sc::SyscallFamily::FileMutation},
    // A ring of io_uring is a descriptor, and its requests and a transfer move
    // the bytes of a file, so the four calls are calls of the file surface.
    {sc::SyscallId::io_uring_setup, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::io_uring_enter, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::sendfile, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::copy_file_range, sc::SyscallFamily::FileMutation},
    // The control call of a descriptor configures the file or the device
    // behind it, such as the hardware stamps of the NIC of a socket.
    {sc::SyscallId::ioctl, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::fallocate, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::fcntl, sc::SyscallFamily::FileMutation},
    // A move of a descriptor is kin of the duplicate of fcntl, and the close
    // of a range of descriptors is kin of close.
    {sc::SyscallId::dup3, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::close_range, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::ftruncate, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::linkat, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::memfd_create, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::mkdirat, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::openat2, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::renameat, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::renameat2, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::unlinkat, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::fchown, sc::SyscallFamily::FileMutation},
    {sc::SyscallId::fchmod, sc::SyscallFamily::FileMutation},
    // A lock of an open file changes no byte, but each other open of the file
    // meets it.
    {sc::SyscallId::flock, sc::SyscallFamily::FileMutation},

    {sc::SyscallId::mmap, sc::SyscallFamily::MemoryMapping},
    {sc::SyscallId::munmap, sc::SyscallFamily::MemoryMapping},
    {sc::SyscallId::mprotect, sc::SyscallFamily::MemoryMapping},
    {sc::SyscallId::madvise, sc::SyscallFamily::MemoryMapping},
    {sc::SyscallId::process_madvise, sc::SyscallFamily::MemoryMapping},
    // Page locking is an attribute of an existing mapping, so it is a
    // mapping call.
    {sc::SyscallId::mlock2, sc::SyscallFamily::MemoryMapping},
    {sc::SyscallId::mlock, sc::SyscallFamily::MemoryMapping},
    {sc::SyscallId::munlock, sc::SyscallFamily::MemoryMapping},
    // The residency of a page is a read of an existing mapping.
    {sc::SyscallId::mincore, sc::SyscallFamily::MemoryMapping},
    // A memory policy is an attribute of a mapping or of the pages that a
    // thread touches, and the census reads the node of existing pages.
    {sc::SyscallId::mbind, sc::SyscallFamily::MemoryMapping},
    {sc::SyscallId::move_pages, sc::SyscallFamily::MemoryMapping},
    {sc::SyscallId::get_mempolicy, sc::SyscallFamily::MemoryMapping},
    {sc::SyscallId::set_mempolicy, sc::SyscallFamily::MemoryMapping},

    {sc::SyscallId::futex, sc::SyscallFamily::ThreadSync},
    {sc::SyscallId::sched_yield, sc::SyscallFamily::ThreadSync},
    {sc::SyscallId::sched_setaffinity, sc::SyscallFamily::ThreadSync},
    {sc::SyscallId::sched_setattr, sc::SyscallFamily::ThreadSync},
    // A read of a scheduler knob touches the same kernel surface as a
    // write of it.
    {sc::SyscallId::sched_getaffinity, sc::SyscallFamily::ThreadSync},
    {sc::SyscallId::sched_getattr, sc::SyscallFamily::ThreadSync},
    // A barrier on each running thread of the process waits for the
    // interrupt of each CPU that runs one.
    {sc::SyscallId::membarrier, sc::SyscallFamily::ThreadSync},
    // The policy and the nice value of a thread are scheduler knobs too.
    {sc::SyscallId::sched_setscheduler, sc::SyscallFamily::ThreadSync},
    {sc::SyscallId::setpriority, sc::SyscallFamily::ThreadSync},
    // A wait on a descriptor and a sleep each park the caller until an
    // event or a deadline.  eventfd makes the descriptor that such a wait
    // reads, so the table files it with the waits.
    {sc::SyscallId::poll, sc::SyscallFamily::ThreadSync},
    {sc::SyscallId::epoll_wait, sc::SyscallFamily::ThreadSync},
    {sc::SyscallId::eventfd, sc::SyscallFamily::ThreadSync},
    {sc::SyscallId::nanosleep, sc::SyscallFamily::ThreadSync},
    {sc::SyscallId::clock_nanosleep, sc::SyscallFamily::ThreadSync},

    {sc::SyscallId::socket, sc::SyscallFamily::NetworkIo},
    {sc::SyscallId::connect, sc::SyscallFamily::NetworkIo},
    {sc::SyscallId::sendmsg, sc::SyscallFamily::NetworkIo},
    {sc::SyscallId::recvmsg, sc::SyscallFamily::NetworkIo},
    {sc::SyscallId::socketpair, sc::SyscallFamily::NetworkIo},
    // A pipe makes the two connected ends of a byte stream, as socketpair
    // does.
    {sc::SyscallId::pipe2, sc::SyscallFamily::NetworkIo},
    {sc::SyscallId::setsockopt, sc::SyscallFamily::NetworkIo},
    {sc::SyscallId::getsockopt, sc::SyscallFamily::NetworkIo},
    {sc::SyscallId::shutdown, sc::SyscallFamily::NetworkIo},
    {sc::SyscallId::bind, sc::SyscallFamily::NetworkIo},
    {sc::SyscallId::sendto, sc::SyscallFamily::NetworkIo},
    {sc::SyscallId::recvfrom, sc::SyscallFamily::NetworkIo},

    {sc::SyscallId::clone, sc::SyscallFamily::ProcessControl},
    {sc::SyscallId::execve, sc::SyscallFamily::ProcessControl},

    {sc::SyscallId::ptrace, sc::SyscallFamily::Privilege},
    {sc::SyscallId::capset, sc::SyscallFamily::Privilege},
    {sc::SyscallId::prctl, sc::SyscallFamily::Privilege},
    // bpf(2) needs CAP_BPF.  perf_event_open(2) needs CAP_PERFMON or
    // CAP_SYS_ADMIN.
    {sc::SyscallId::bpf, sc::SyscallFamily::Privilege},
    {sc::SyscallId::perf_event_open, sc::SyscallFamily::Privilege},
};

inline constexpr std::size_t syscall_family_row_count = sizeof(syscall_family_table) / sizeof(SyscallFamilyRow);

// The table by the ordinal of the call: how many rows name the call, and the
// family of the first of them.
struct SyscallsByOrdinal final {
    std::uint8_t rows[syscall_family_row_count]{};
    sc::SyscallFamily families[syscall_family_row_count]{};
};

// One pass over the table.  The ordinals of the calls are dense from zero, so
// a call whose ordinal is past the count of the rows has no row.  Each atom of
// the roster reads one element of the result in each includer, and a search of
// the table for each atom would take 15,000 steps.  Complexity: linear in the
// table.
[[nodiscard]] consteval SyscallsByOrdinal order_syscalls_() noexcept {
    SyscallsByOrdinal ordered{};
    for (const SyscallFamilyRow& row : syscall_family_table) {
        const std::size_t ordinal = static_cast<std::size_t>(row.call);
        if (ordinal >= syscall_family_row_count) continue;
        if (ordered.rows[ordinal] == 0) ordered.families[ordinal] = row.family;
        ++ordered.rows[ordinal];
    }
    return ordered;
}
inline constexpr SyscallsByOrdinal syscalls_by_ordinal = order_syscalls_();

// How many rows of the table name the call.  Complexity: constant.
[[nodiscard]] consteval std::size_t syscall_rows_naming_(sc::SyscallId id) noexcept {
    const std::size_t ordinal = static_cast<std::size_t>(id);
    return ordinal < syscall_family_row_count ? syscalls_by_ordinal.rows[ordinal] : 0;
}

// The family of a call.  The check file of this header proves that every
// call holds exactly one row.  A value with no row gets the top of the
// chain, the most restrictive answer.  Complexity: constant.
[[nodiscard]] consteval sc::SyscallFamily syscall_family_of_(sc::SyscallId id) noexcept {
    if (syscall_rows_naming_(id) == 0) return sc::SyscallFamily::Privilege;
    return syscalls_by_ordinal.families[static_cast<std::size_t>(id)];
}

// The effects that a family of calls needs from its context.
struct syscall_family_effects {
    bool needs_io = true;
    bool needs_block = true;
};

struct SyscallEffectsRow final {
    sc::SyscallFamily family{};
    syscall_family_effects effects{};
};

// One row per family.  The check file of this header requires each
// enumerator of SyscallFamily to hold exactly one row, as it does for
// the calls.
inline constexpr SyscallEffectsRow syscall_family_effects_table[] = {
    {sc::SyscallFamily::NoSyscall, {.needs_io = false, .needs_block = false}},
    {sc::SyscallFamily::VdsoOnly, {.needs_io = false, .needs_block = false}},
    {sc::SyscallFamily::ReadOnlyState, {.needs_io = true, .needs_block = false}},
    {sc::SyscallFamily::FileMetadataRead, {.needs_io = true, .needs_block = true}},
    {sc::SyscallFamily::FileMutation, {.needs_io = true, .needs_block = true}},
    {sc::SyscallFamily::MemoryMapping, {.needs_io = true, .needs_block = true}},
    {sc::SyscallFamily::ThreadSync, {.needs_io = false, .needs_block = true}},
    {sc::SyscallFamily::NetworkIo, {.needs_io = true, .needs_block = true}},
    {sc::SyscallFamily::ProcessControl, {.needs_io = true, .needs_block = true}},
    {sc::SyscallFamily::Privilege, {.needs_io = true, .needs_block = true}},
};

// How many rows of the family table name the family.  Complexity: linear in
// the table.
[[nodiscard]] consteval std::size_t syscall_family_rows_naming_(sc::SyscallFamily family) noexcept {
    std::size_t rows = 0;
    for (const SyscallEffectsRow& row : syscall_family_effects_table) {
        if (row.family == family) ++rows;
    }
    return rows;
}

// The effects of a family.  A family with no row gets IO and Block, the
// most restrictive answer, and the check file of this header refuses
// such a family.
[[nodiscard]] consteval syscall_family_effects syscall_family_effects_of_(sc::SyscallFamily family) noexcept {
    for (const SyscallEffectsRow& row : syscall_family_effects_table) {
        if (row.family == family) return row.effects;
    }
    return syscall_family_effects{};
}

// The calls whose result can change from run to run with the same inputs:
// a read of a clock or of the core, a wait whose end depends on the
// schedule, a receive from a peer, the id of the process or of the thread,
// what the process used, and the state of the host that sysinfo reads (the
// uptime, the load and the free memory).  The node of a page and the memory
// policy that a thread takes from its parent process also change from host to
// host, and so do the options that the kernel reads off the state of a
// connection.  Each one lifts Nondet.  The other calls of a family give the
// same result for the same inputs.
inline constexpr sc::SyscallId syscall_nondet_calls[] = {
    sc::SyscallId::clock_gettime,  sc::SyscallId::gettimeofday,
    sc::SyscallId::getcpu_vdso,    sc::SyscallId::futex,
    sc::SyscallId::poll,           sc::SyscallId::epoll_wait,
    sc::SyscallId::nanosleep,      sc::SyscallId::clock_nanosleep,
    sc::SyscallId::recvmsg,        sc::SyscallId::getpid,
    sc::SyscallId::gettid,         sc::SyscallId::sysinfo,
    sc::SyscallId::pidfd_open,     sc::SyscallId::move_pages,
    sc::SyscallId::get_mempolicy,  sc::SyscallId::getsockopt,
    sc::SyscallId::recvfrom,       sc::SyscallId::getrusage,
    sc::SyscallId::io_uring_enter,
};

// True when the call lifts Nondet.  Complexity: linear in the list.
[[nodiscard]] consteval bool is_nondet_call_(sc::SyscallId id) noexcept {
    for (const sc::SyscallId listed : syscall_nondet_calls) {
        if (listed == id) return true;
    }
    return false;
}

// True when a call of the family lifts Nondet.  Complexity: the product of
// the list and the table of the calls.
[[nodiscard]] consteval bool has_nondet_call_(sc::SyscallFamily family) noexcept {
    for (const sc::SyscallId listed : syscall_nondet_calls) {
        if (syscall_family_of_(listed) == family) return true;
    }
    return false;
}

// The family one step below a family on the chain.  NoSyscall is the
// bottom, and it answers itself.  The switch names each family, so a new
// family needs a case of its own.
[[nodiscard]] consteval sc::SyscallFamily family_below_(sc::SyscallFamily family) noexcept {
    switch (family) {
        case sc::SyscallFamily::VdsoOnly:
            return sc::SyscallFamily::NoSyscall;
        case sc::SyscallFamily::ReadOnlyState:
            return sc::SyscallFamily::VdsoOnly;
        case sc::SyscallFamily::FileMetadataRead:
            return sc::SyscallFamily::ReadOnlyState;
        case sc::SyscallFamily::FileMutation:
            return sc::SyscallFamily::FileMetadataRead;
        case sc::SyscallFamily::MemoryMapping:
            return sc::SyscallFamily::FileMutation;
        case sc::SyscallFamily::ThreadSync:
            return sc::SyscallFamily::MemoryMapping;
        case sc::SyscallFamily::NetworkIo:
            return sc::SyscallFamily::ThreadSync;
        case sc::SyscallFamily::ProcessControl:
            return sc::SyscallFamily::NetworkIo;
        case sc::SyscallFamily::Privilege:
            return sc::SyscallFamily::ProcessControl;
        case sc::SyscallFamily::NoSyscall:
        default:
            return sc::SyscallFamily::NoSyscall;
    }
}

// The effects of a family atom.  The atom names each call of its family
// and of each family below it on the chain, so it lifts the union of their
// effects: a family that names a wider kernel surface never lifts less.
// Complexity: the depth of the chain times the table of the families.
[[nodiscard]] consteval syscall_family_effects syscall_chain_effects_of_(sc::SyscallFamily family) noexcept {
    const syscall_family_effects own = syscall_family_effects_of_(family);
    if (family == sc::SyscallFamily::NoSyscall) return own;
    const syscall_family_effects lower = syscall_chain_effects_of_(family_below_(family));
    return {.needs_io = own.needs_io || lower.needs_io, .needs_block = own.needs_block || lower.needs_block};
}

// True when a call of the family, or of a family below it on the chain,
// lifts Nondet.  Complexity: the depth of the chain times that of
// has_nondet_call_.
[[nodiscard]] consteval bool has_nondet_call_on_chain_(sc::SyscallFamily family) noexcept {
    if (has_nondet_call_(family)) return true;
    return family != sc::SyscallFamily::NoSyscall && has_nondet_call_on_chain_(family_below_(family));
}

template <bool IsNondet>
using nondet_row_t = std::conditional_t<IsNondet, ::foundation::effects::Row<::foundation::effects::Effect::Nondet>,
                                        ::foundation::effects::Row<>>;

// The IO and the Block of a set of effects.
template <syscall_family_effects Effects>
using io_block_row_t = ::foundation::effects::row_union_t<
    std::conditional_t<Effects.needs_io, ::foundation::effects::Row<::foundation::effects::Effect::IO>,
                       ::foundation::effects::Row<>>,
    std::conditional_t<Effects.needs_block, ::foundation::effects::Row<::foundation::effects::Effect::Block>,
                       ::foundation::effects::Row<>>>;

// The row of a family atom: the union of the rows of each call that it
// names, on its family and on each family below it.
template <sc::SyscallFamily F>
using syscall_family_row_t = ::foundation::effects::row_union_t<io_block_row_t<syscall_chain_effects_of_(F)>,
                                                                nondet_row_t<has_nondet_call_on_chain_(F)>>;

// The row of one call: the IO and Block of its own family, and Nondet when
// the call itself lifts it.
template <sc::SyscallId Id>
using syscall_call_row_t =
    ::foundation::effects::row_union_t<io_block_row_t<syscall_family_effects_of_(syscall_family_of_(Id))>,
                                       nondet_row_t<is_nondet_call_(Id)>>;

// A value of SyscallId that names a call of the catalog.  A cast from an
// integer can make any value of the underlying type, and such a value
// holds no row.
[[nodiscard]] consteval bool is_catalogued_call_(sc::SyscallId id) noexcept { return syscall_rows_naming_(id) == 1; }

// A value of SyscallFamily that names a family of the chain: a value
// that holds exactly one row of the family table.  The check file of
// this header proves that each enumerator holds one row and that the
// table has one row for each enumerator, so these values are the
// enumerators.  A cast from an integer can make any value of the
// underlying type, and such a value holds no row.
[[nodiscard]] consteval bool is_catalogued_family_(sc::SyscallFamily family) noexcept {
    return syscall_family_rows_naming_(family) == 1;
}

}  // namespace fixy::atom::detail

namespace fixy::atom::syscall {

// One call.  The family and the row come from the tables, so a site names
// only the call.  A value that names no call of the catalog is refused,
// so the value after the loop in syscall_family_of_ is never reached.
template <SyscallId Id>
    requires(::fixy::atom::detail::is_catalogued_call_(Id))
struct per final : lifting_atom_of<Axis::SyscallSurface, ::fixy::atom::detail::syscall_call_row_t<Id>> {
    static constexpr SyscallId id = Id;
    static constexpr SyscallFamily family = ::fixy::atom::detail::syscall_family_of_(Id);
};

// A whole family.  A value that names no family of the chain is refused.
template <SyscallFamily F>
    requires(::fixy::atom::detail::is_catalogued_family_(F))
struct family final : lifting_atom_of<Axis::SyscallSurface, ::fixy::atom::detail::syscall_family_row_t<F>> {
    static constexpr SyscallFamily tier = F;
};

}  // namespace fixy::atom::syscall

namespace fixy::atom::detail {

// Every call, in the order of the enumerators.  The atom is a template,
// and the namespace walk of every_atom_in_is_rostered_ sees no
// instantiation of a template.  So the check file of this header walks
// the enumerators of SyscallId and requires each to hold exactly one atom
// of this list.  A new call with no atom here fails the build.
using syscall_call_atom_roster = Pack<
    syscall::per<sc::SyscallId::clock_gettime>, syscall::per<sc::SyscallId::clock_getres>,
    syscall::per<sc::SyscallId::getcpu_vdso>, syscall::per<sc::SyscallId::gettimeofday>,
    syscall::per<sc::SyscallId::getpid>, syscall::per<sc::SyscallId::getppid>, syscall::per<sc::SyscallId::getuid>,
    syscall::per<sc::SyscallId::geteuid>, syscall::per<sc::SyscallId::getgid>, syscall::per<sc::SyscallId::gettid>,
    syscall::per<sc::SyscallId::uname>, syscall::per<sc::SyscallId::sysinfo>, syscall::per<sc::SyscallId::open>,
    syscall::per<sc::SyscallId::openat>, syscall::per<sc::SyscallId::close>, syscall::per<sc::SyscallId::read>,
    syscall::per<sc::SyscallId::write>, syscall::per<sc::SyscallId::pread>, syscall::per<sc::SyscallId::pwrite>,
    syscall::per<sc::SyscallId::fsync>, syscall::per<sc::SyscallId::fdatasync>, syscall::per<sc::SyscallId::mmap>,
    syscall::per<sc::SyscallId::munmap>, syscall::per<sc::SyscallId::mprotect>, syscall::per<sc::SyscallId::madvise>,
    syscall::per<sc::SyscallId::futex>, syscall::per<sc::SyscallId::sched_yield>,
    syscall::per<sc::SyscallId::sched_setaffinity>, syscall::per<sc::SyscallId::socket>,
    syscall::per<sc::SyscallId::connect>, syscall::per<sc::SyscallId::sendmsg>, syscall::per<sc::SyscallId::recvmsg>,
    syscall::per<sc::SyscallId::clone>, syscall::per<sc::SyscallId::execve>, syscall::per<sc::SyscallId::ptrace>,
    syscall::per<sc::SyscallId::capset>, syscall::per<sc::SyscallId::sched_setattr>,
    syscall::per<sc::SyscallId::mlock2>, syscall::per<sc::SyscallId::mlock>, syscall::per<sc::SyscallId::munlock>,
    syscall::per<sc::SyscallId::prctl>, syscall::per<sc::SyscallId::bpf>, syscall::per<sc::SyscallId::perf_event_open>,
    syscall::per<sc::SyscallId::sched_getaffinity>, syscall::per<sc::SyscallId::sched_getattr>,
    syscall::per<sc::SyscallId::poll>, syscall::per<sc::SyscallId::epoll_wait>, syscall::per<sc::SyscallId::eventfd>,
    syscall::per<sc::SyscallId::nanosleep>, syscall::per<sc::SyscallId::clock_nanosleep>,
    syscall::per<sc::SyscallId::socketpair>, syscall::per<sc::SyscallId::mincore>,
    syscall::per<sc::SyscallId::sched_setscheduler>, syscall::per<sc::SyscallId::setpriority>,
    syscall::per<sc::SyscallId::pidfd_open>, syscall::per<sc::SyscallId::io_uring_setup>,
    syscall::per<sc::SyscallId::sendfile>, syscall::per<sc::SyscallId::copy_file_range>,
    syscall::per<sc::SyscallId::mbind>, syscall::per<sc::SyscallId::move_pages>,
    syscall::per<sc::SyscallId::get_mempolicy>, syscall::per<sc::SyscallId::set_mempolicy>,
    syscall::per<sc::SyscallId::setsockopt>, syscall::per<sc::SyscallId::getsockopt>,
    syscall::per<sc::SyscallId::shutdown>, syscall::per<sc::SyscallId::bind>, syscall::per<sc::SyscallId::sendto>,
    syscall::per<sc::SyscallId::recvfrom>, syscall::per<sc::SyscallId::ioctl>, syscall::per<sc::SyscallId::fallocate>,
    syscall::per<sc::SyscallId::fcntl>, syscall::per<sc::SyscallId::fstat>, syscall::per<sc::SyscallId::ftruncate>,
    syscall::per<sc::SyscallId::linkat>, syscall::per<sc::SyscallId::memfd_create>,
    syscall::per<sc::SyscallId::mkdirat>, syscall::per<sc::SyscallId::newfstatat>, syscall::per<sc::SyscallId::openat2>,
    syscall::per<sc::SyscallId::renameat>, syscall::per<sc::SyscallId::renameat2>,
    syscall::per<sc::SyscallId::unlinkat>, syscall::per<sc::SyscallId::statx>, syscall::per<sc::SyscallId::pipe2>,
    syscall::per<sc::SyscallId::dup3>, syscall::per<sc::SyscallId::close_range>, syscall::per<sc::SyscallId::getrlimit>,
    syscall::per<sc::SyscallId::fstatfs>, syscall::per<sc::SyscallId::membarrier>,
    syscall::per<sc::SyscallId::process_madvise>, syscall::per<sc::SyscallId::fchown>,
    syscall::per<sc::SyscallId::fchmod>, syscall::per<sc::SyscallId::flock>, syscall::per<sc::SyscallId::getrusage>,
    syscall::per<sc::SyscallId::io_uring_enter>>;

// Every family, in the order of the chain.  The check file holds this
// list to the enumerators of SyscallFamily in the same way.
using syscall_family_atom_roster =
    Pack<syscall::family<sc::SyscallFamily::NoSyscall>, syscall::family<sc::SyscallFamily::VdsoOnly>,
         syscall::family<sc::SyscallFamily::ReadOnlyState>, syscall::family<sc::SyscallFamily::FileMetadataRead>,
         syscall::family<sc::SyscallFamily::FileMutation>, syscall::family<sc::SyscallFamily::MemoryMapping>,
         syscall::family<sc::SyscallFamily::ThreadSync>, syscall::family<sc::SyscallFamily::NetworkIo>,
         syscall::family<sc::SyscallFamily::ProcessControl>, syscall::family<sc::SyscallFamily::Privilege>>;

// Every call and every family.  The two lists name each atom, so an
// includer evaluates the constraint of each atom and no reflection.
using syscall_atom_roster = pack_concat_t<syscall_call_atom_roster, syscall_family_atom_roster>;

}  // namespace fixy::atom::detail
