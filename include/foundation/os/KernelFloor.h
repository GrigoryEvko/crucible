#pragma once

// The release of the kernel that the raw system calls of the base need, and
// the start-up check of it.
//
// A raw call has no fallback of the C library, so an older kernel gives
// ENOSYS where the C library gave a result.  minimum_kernel() gives the
// largest release that a call of the enumeration Syscall needs on the
// architecture of the build, other than a feature call and a fallback call.
// The door file src/foundation/os/Syscall.cpp gives the release of each
// enumerator and derives the minimum from them.  A new enumerator with a
// newer release raises the minimum with no other edit.
//
// Feature calls
//   A feature call is a call that the caller of a door chooses, and that no
//   other door needs: renameat2 for the commit that refuses an existing
//   target, copy_file_range for the copy between two files, io_uring_setup
//   and io_uring_enter for the ring of io_uring, sched_setattr and sched_getattr for the
//   scheduling attributes of fixy/os/Sched.h, mlock2 for the lock of a page
//   when it faults in (fixy/os/Pages.h), perf_event_open for a perf
//   event of fixy/os/PerfEvent.h, bpf for a BPF object of fixy/os/Bpf.h,
//   and membarrier for the barrier of the process of
//   foundation/os/ProcessBarrier.h.  Its door gives the error enosys
//   of an older kernel to its caller in the Result of the door.  An older
//   kernel then refuses the feature and not the process, so the minimum does
//   not count the release of a feature call.  A kernel with no perf events
//   also gives enosys for perf_event_open.
//
// Fallback calls
//   A fallback call is a call whose door does the same work with older calls
//   on a kernel that lacks it: close_range, which the child of the start of a
//   program of foundation/os/ChildProcess.h replaces with one close for each
//   descriptor, and process_madvise, which the page source door of
//   foundation/os/PageSource.h replaces with one madvise for each range.  The
//   minimum does not count its release, and the flag rows
//   close_descriptor_range and advise_ranges state the fallback in the report
//   of the rows.
//
// The start-up check is a function of that door file that the loader runs
// before main, and before the constructors of the other objects, in each
// program and each shared library that links the primitive.  It reads the
// release of the running kernel one time with uname.  An older kernel, or a
// release text that does not start with MAJOR.MINOR, ends the process with
// a message on standard error that names the two releases.  The check keeps
// the release that it read for running_kernel(), and holds no other state.
// After it admits the kernel, it runs the start-up check of the null page of
// foundation/os/NullPage.h.
//
// Flags
//   A flag is a word that a door passes in an argument of a call, such as an
//   advice of madvise, a flag of the setup of a ring of io_uring, or the
//   name of a socket option.  A kernel older than the release of a flag
//   refuses the call, often with einval, far from its cause.  So each flag
//   that the doors of foundation/os and fixy/os pass has a row of
//   flag_floor: the release that added the word, the need of its door, and
//   the fallback of the caller.  A word that came before 2.6.0, the first
//   release of x86_64, has no row, because each release of the base has it.
//   - A flag that a door needs in each call is a row of the need each_call.
//     minimum_kernel() counts its release, so the start-up check ends the
//     process on a kernel that lacks it, with the text of the floor.
//   - A flag that the caller of a door chooses is a row of the need
//     fallback.  Its door gives the error of the kernel to its caller in the
//     Result of the door, and the row states what the caller does then.  The
//     start-up check does not refuse such a row, and the process runs.  The
//     init door of foundation/effects/Effect.h states each such row that the
//     running kernel lacks, one time in the process, through
//     report_kernel_fallbacks_once.  The load of a program or of a shared
//     library writes nothing, so a library in a host process stays silent
//     until the host opens the init door.
//   judge_flag gives the verdict of one row for a release.  Each row above
//   the floor is a fallback row, so a new feature of the kernel does not
//   raise the release that the base needs.  The door file of each word
//   compares the word with its kernel header, and the rows give only the
//   releases.
//
// This header is in the floor layer F0_os of utils/rule-table.txt.

#include <compare>
#include <cstdint>

namespace foundation::os {

// A release of the kernel, as uname gives it: MAJOR.MINOR.PATCH.
struct KernelVersion {
    std::uint16_t major = 0;
    std::uint16_t minor = 0;
    std::uint16_t patch = 0;

    friend constexpr std::strong_ordering operator<=>(KernelVersion const&, KernelVersion const&) noexcept = default;
};

// The largest release that a call of the enumeration Syscall, or a flag
// that a door needs in each call, needs on the architecture of the build.
[[nodiscard]] KernelVersion minimum_kernel() noexcept;

// The release of the running kernel that the start-up check read with uname,
// in this program or this shared library.  It is the zero release before the
// check runs, and the check ends the process on a release that it refuses.
// The check reads the release one time in the process, and each call reads
// that value with no system call.  So mint_flag_admitted on the running kernel
// (foundation/os/FlagAdmitted.h) costs one load and the compare of one row in
// each door that picks its arm with it.
[[nodiscard]] KernelVersion running_kernel() noexcept;

// Writes to standard error the text of format_start_report of
// foundation/os/KernelFallbacks.h for the release running, one time in the
// process: each fallback row that the release lacks, and each function that the
// vDSO of the process does not give.  One cell of the process holds the fact of
// the report, so only the first call writes, in the program or in any of its
// shared libraries, and each later call writes nothing.  The first call also
// spends the report when there is nothing to state.  The init door calls it with
// running_kernel(), and a test calls it with a release that lacks rows.
void report_kernel_fallbacks_once(KernelVersion running) noexcept;

namespace detail {

// The start-up check of the null page of foundation/os/NullPage.h, which
// src/foundation/os/NullPage.cpp defines.  Only the start-up check of the
// kernel floor calls it, after it admits the kernel.  A setting of
// vm.mmap_min_addr of null_page_bytes or more returns, and each other
// setting ends the process through fatal().
void refuse_a_mapped_null_page_() noexcept;

}  // namespace detail

// A flag that a door of the base passes to the kernel.  The comment of each
// enumerator names the word of the kernel header, and the door that passes
// it.
enum class KernelFlag : std::uint8_t {
    // O_CLOEXEC of each open of the file doors.
    open_close_on_exec,
    // F_DUPFD_CLOEXEC of the duplicate of a handle of fixy/os/Handle.h.
    duplicate_close_on_exec,
    // O_SYNC with the bit of a full sync, of a durable open of fixy/os/Fs.h.
    open_full_sync,
    // O_PATH of the open of a directory of the file doors.
    open_path,
    // O_TMPFILE of the open of a file with no name of fixy/os/Fs.h.
    open_temporary,
    // AT_FDCWD and AT_SYMLINK_NOFOLLOW of the calls of the *at family.
    at_family_words,
    // AT_EMPTY_PATH, AT_STATX_DONT_SYNC and STATX_TYPE of the read of the type
    // of an opened descriptor of fixy/os/Fd.h.
    status_words,
    // RESOLVE_BENEATH and RESOLVE_NO_MAGICLINKS of each open with openat2.
    resolve_beneath,
    // MAP_HUGETLB of a map of huge pages of fixy/os/Mmap.h.
    map_huge_tlb,
    // MAP_HUGE_2MB, the size of the huge pages of such a map.
    map_huge_2mb,
    // MAP_FIXED_NOREPLACE of the fixed map of foundation/os/GuardedRegion.h.
    map_fixed_no_replace,
    // MADV_REMOVE of the release of a range of a shared map.
    advise_remove,
    // MADV_HUGEPAGE and MADV_NOHUGEPAGE of fixy/os/Pages.h.
    advise_huge_page,
    // MADV_DONTDUMP of a map that a core dump must not hold.
    advise_dont_dump,
    // MADV_FREE of the lazy release of a range.
    advise_free,
    // MADV_DONTNEED_LOCKED of the decommit of the page source door of
    // foundation/os/PageSource.h, for a range that a lock holds.
    advise_dont_need_locked,
    // MADV_WIPEONFORK of a range that a child process gets as zeros.
    advise_wipe_on_fork,
    // MADV_POPULATE_READ of the test of a foreign object of
    // fixy/os/LockedMmap.h.
    advise_populate_read,
    // MADV_POPULATE_WRITE of the populate door of fixy/os/Pages.h and of the
    // populate of the page source door of foundation/os/PageSource.h.
    advise_populate_write,
    // MADV_COLLAPSE of the collapse door of fixy/os/Pages.h and of the
    // collapse of the page source door.
    advise_collapse,
    // MADV_GUARD_INSTALL of a range that waits for its unmap, of
    // foundation/os/RangeEnd.h.
    advise_guard_install,
    // MLOCK_ONFAULT of the lock door of fixy/os/Pages.h.
    lock_on_fault,
    // MPOL_BIND and MPOL_MF_STRICT of the memory policy door.
    memory_policy_bind,
    // MPOL_MF_MOVE of the memory policy door.
    memory_policy_move,
    // MPOL_PREFERRED and MPOL_INTERLEAVE of the bind of the page source door
    // of foundation/os/PageSource.h.
    memory_policy_preferred,
    // MPOL_PREFERRED_MANY of the bind of the page source door and of the
    // memory policy door.
    memory_policy_preferred_many,
    // FUTEX_PRIVATE_FLAG of each futex call.
    futex_private,
    // FUTEX_WAIT_BITSET of the wait of the futex door.
    futex_wait_bitset,
    // SCHED_BATCH of the scheduling doors of fixy/os/Sched.h.
    sched_batch,
    // SCHED_IDLE of the scheduling doors.
    sched_idle,
    // SCHED_DEADLINE of the scheduling attributes.
    sched_deadline,
    // PR_SET_THP_DISABLE and PR_GET_THP_DISABLE of the THP door of
    // fixy/os/Pages.h.
    thp_setting,
    // The flags of a refusal of huge pages, such as
    // PR_THP_DISABLE_EXCEPT_ADVISED, which the THP door passes as the third
    // argument of PR_SET_THP_DISABLE.
    thp_refusal_flags,
    // RENAME_NOREPLACE of the commit of fixy/os/Fs.h.
    rename_no_replace,
    // RENAME_EXCHANGE of the log aside door of fixy/os/Fs.h.
    rename_exchange,
    // PERF_FLAG_FD_CLOEXEC of fixy/os/PerfEvent.h.
    perf_close_on_exec,
    // SOCK_CLOEXEC of the socket doors of fixy/os/Socket.h.
    socket_close_on_exec,
    // SO_TIMESTAMPING, SCM_TIMESTAMPING and SIOCSHWTSTAMP of the timestamp
    // doors of fixy/os/Socket.h.
    timestamping,
    // SO_MAX_PACING_RATE of the pacing door.
    max_pacing_rate,
    // TCP_CONGESTION of the TCP option doors.
    tcp_congestion,
    // TCP_CC_INFO of the TCP option doors.
    tcp_congestion_info,
    // TCP_RTO_MIN_US of the TCP option doors.
    tcp_rto_min_us,
    // IORING_SETUP_IOPOLL and IORING_SETUP_SQPOLL of fixy/os/Io.h.
    ring_poll,
    // IORING_SETUP_CQSIZE of a ring with its own count of completions.
    ring_completion_size,
    // IORING_SETUP_COOP_TASKRUN of fixy/os/Io.h.
    ring_coop_taskrun,
    // IORING_SETUP_SINGLE_ISSUER of fixy/os/Io.h.
    ring_single_issuer,
    // IORING_SETUP_DEFER_TASKRUN of fixy/os/Io.h.
    ring_defer_taskrun,
    // CLOCK_PROCESS_CPUTIME_ID and CLOCK_THREAD_CPUTIME_ID of the clock
    // doors of fixy/os/Time.h.
    clock_cpu_time,
    // CLOCK_MONOTONIC_RAW of the clock doors.
    clock_monotonic_raw,
    // CLOCK_BOOTTIME of the clock doors.
    clock_boottime,
    // The clock of a descriptor of a PTP device (FD_TO_CLOCKID).
    clock_of_descriptor,
    // PTP_CLOCK_GETCAPS2 of the capabilities of a PTP clock.
    ptp_clock_caps,
    // BPF_CMPXCHG and BPF_XCHG, the atomic operations of a BPF program that
    // takes and gives a slot of a ring of records (the ring ticket of
    // fixy/os/OwnedMmap.h).  The load of the program passes them.
    bpf_atomics,
    // The commands of the bpf door of fixy/os/Bpf.h that make a map and a
    // program and that read and write a map, and the map types of the door.
    bpf_objects,
    // BPF_BTF_LOAD of the type records of a BPF object.
    bpf_type_info,
    // BPF_RAW_TRACEPOINT_OPEN of the attach of a raw tracepoint program.
    bpf_raw_tracepoint,
    // BPF_LINK_CREATE of a kprobe program with the attach type
    // BPF_TRACE_KPROBE_MULTI, the attach of one program to many functions.
    bpf_many_functions,
    // BPF_LINK_CREATE of a tracing program with the attach type BPF_TRACE_FENTRY_MULTI or
    // BPF_TRACE_FEXIT_MULTI, the attach of one program to many functions by their types.
    // Linux 7.2.0 to 7.2.9 has it too, but there another attach to a function drops the exit
    // programs of each call that is inside of the function.
    bpf_traced_functions,
    // The word recursion_misses of BPF_OBJ_GET_INFO_BY_FD, the runs of a program that
    // the kernel skipped.  Linux 5.12 brought the word, and Linux 6.7 counts in it the
    // runs of a program of a tracepoint record or a kprobe too.
    bpf_skipped_runs,
    // BPF_PROG_TEST_RUN of the run of a program.
    bpf_test_run,
    // BPF_MAP_FREEZE and BPF_F_RDONLY_PROG of a map that no program and no
    // process writes after its load, such as the read-only data of an object.
    bpf_map_freeze,
    // BPF_F_MMAPABLE of an array map that the process maps.
    bpf_mappable_map,
    // The program types of the door other than tracing and syscall.
    bpf_event_programs,
    // BPF_PROG_TYPE_TRACING with the attach type BPF_TRACE_RAW_TP, the
    // program of a tracepoint with BTF types.
    bpf_tracing_program,
    // BPF_PROG_TYPE_SYSCALL, a program that only a run of the process starts.
    bpf_syscall_program,
    // BPF_PSEUDO_MAP_IDX and fd_array of a program that names its maps by their
    // index in a list (ProgramShape::maps of fixy/os/Bpf.h).
    bpf_map_index,
    // MFD_CLOEXEC and MFD_ALLOW_SEALING of the sealed memory of fixy/os/Fs.h,
    // and the seals of its F_ADD_SEALS.
    memory_file_seals,
    // MFD_NOEXEC_SEAL of the sealed memory.  Its door itself makes the memory
    // again with no such word on a kernel that lacks it.
    memory_file_no_exec,
    // OPENAT2_REGULAR of the open of a file of fixy/os/Fs.h and of the read
    // of a file of foundation/os/File.h.
    open_regular_only,
    // The call close_range, which the child of the start of a program of
    // foundation/os/ChildProcess.h makes before its exec (a fallback call).
    close_descriptor_range,
    // STATX_ATTR_VERITY of the open of a file with fs-verity of fixy/os/Fs.h,
    // which the read of the type gives in the same call.
    status_attribute_verity,
    // PAGEMAP_SCAN and PAGE_IS_HUGE of the census of a span of the page source
    // door of foundation/os/PageSource.h.
    pagemap_scan,
    // The lock of one mapping that an anonymous fault takes in place of the
    // mmap lock, also the first fault of a mapping with no anon_vma.  The
    // booking of a span of the page source faults huge pages in only under
    // it, so its compaction holds no lock of another thread.
    per_vma_anonymous_fault,
    // PR_GET_AUXV of the start-up read of the auxiliary vector of
    // foundation/os/Auxiliary.h.
    auxiliary_vector_call,
    // PIDFD_SELF_THREAD and MADV_DONTNEED_LOCKED of process_madvise, with which
    // the page source door gives the frames of many ranges back in one call (a
    // fallback call).
    advise_ranges,
};

// What a door does on a kernel that lacks the word of a row.
enum class FlagNeed : std::uint8_t {
    // A door passes the word in each call, and it cannot work without it.
    // minimum_kernel() counts the release of the row.
    each_call,
    // A caller of a door chooses the word.  The door gives the error of the
    // kernel to its caller, and the row states what the caller does then.
    fallback,
};

// The row of one flag: the release that added its word, the need of its
// door, the name of the word, and the fallback of the caller.  Each text is
// a string literal with its zero.  A row of the need each_call has an empty
// fallback text.
struct FlagFloor {
    KernelVersion release{};
    FlagNeed need = FlagNeed::each_call;
    char const* word = "";
    char const* fallback = "";
};

// The release that runs the atomic operations of a BPF program.  The verifier
// and the JIT of x86-64 have them since 5.12, and the JIT of aarch64 since
// 5.18.
#if defined(__aarch64__)
inline constexpr KernelVersion kBpfAtomics{5, 18, 0};
#else
inline constexpr KernelVersion kBpfAtomics{5, 12, 0};
#endif

// The row of FLAG.  The releases come from the kernel history.  An
// enumerator with no row gives the empty row of the default, which has no
// word, and the walk of the rows in test_os_floor refuses it.
[[nodiscard]] constexpr FlagFloor flag_floor(KernelFlag flag) noexcept {
    switch (flag) {
        case KernelFlag::open_close_on_exec:
            return FlagFloor{.release = {2, 6, 23}, .need = FlagNeed::each_call, .word = "O_CLOEXEC"};
        case KernelFlag::duplicate_close_on_exec:
            return FlagFloor{.release = {2, 6, 24}, .need = FlagNeed::each_call, .word = "F_DUPFD_CLOEXEC"};
        case KernelFlag::open_full_sync:
            return FlagFloor{.release = {2, 6, 33},
                             .need = FlagNeed::fallback,
                             .word = "O_SYNC",
                             .fallback = "An older kernel reads the word as O_DSYNC and gives no error. A write then "
                                         "waits for its data, and not for each change of the metadata."};
        case KernelFlag::open_path:
            return FlagFloor{.release = {2, 6, 39}, .need = FlagNeed::each_call, .word = "O_PATH"};
        case KernelFlag::open_temporary:
            return FlagFloor{.release = {3, 11, 0},
                             .need = FlagNeed::fallback,
                             .word = "O_TMPFILE",
                             .fallback = "The open gives the error of the kernel. The caller writes a file with a "
                                         "name and renames it."};
        case KernelFlag::at_family_words:
            return FlagFloor{
                .release = {2, 6, 16}, .need = FlagNeed::each_call, .word = "AT_FDCWD, AT_SYMLINK_NOFOLLOW"};
        case KernelFlag::status_words:
            return FlagFloor{.release = {4, 11, 0},
                             .need = FlagNeed::each_call,
                             .word = "AT_EMPTY_PATH, AT_STATX_DONT_SYNC, STATX_TYPE"};
        case KernelFlag::status_attribute_verity:
            return FlagFloor{.release = {5, 5, 0}, .need = FlagNeed::each_call, .word = "STATX_ATTR_VERITY"};
        case KernelFlag::pagemap_scan:
            return FlagFloor{.release = {6, 7, 0},
                             .need = FlagNeed::fallback,
                             .word = "PAGEMAP_SCAN, PAGE_IS_HUGE",
                             .fallback = "No broker of huge pages starts, because the census of a span takes the "
                                         "proof of this row. The allocator takes spans of base pages."};
        // Linux 6.4 takes the lock of one mapping for an anonymous fault, but
        // lock_vma_under_rcu refuses a mapping with no anon_vma, so the first
        // fault of a fresh mapping, the fault of a booking, retries under the
        // mmap lock.  Linux 6.10 prepares the anon_vma under the lock of the
        // mapping: a373baed5a9d ("mm: delay the check for a NULL anon_vma")
        // moves the check into vmf_anon_prepare, and 737019cf6ac5 ("mm:
        // optimise vmf_anon_prepare() for VMAs without an anon_vma") runs
        // __anon_vma_prepare there under a read trylock of the mmap lock, in
        // place of a retry of the whole fault.
        case KernelFlag::per_vma_anonymous_fault:
            return FlagFloor{.release = {6, 10, 0},
                             .need = FlagNeed::fallback,
                             .word = "the lock of one mapping of an anonymous fault",
                             .fallback = "No broker of huge pages starts, because a booking takes the proof of this "
                                         "row, so no fault of a booking compacts under the mmap lock. The allocator "
                                         "takes spans of base pages."};
        case KernelFlag::resolve_beneath:
            return FlagFloor{
                .release = {5, 6, 0}, .need = FlagNeed::each_call, .word = "RESOLVE_BENEATH, RESOLVE_NO_MAGICLINKS"};
        case KernelFlag::map_huge_tlb:
            return FlagFloor{.release = {2, 6, 32},
                             .need = FlagNeed::fallback,
                             .word = "MAP_HUGETLB",
                             .fallback = "The map gives the error of the kernel. The caller maps pages of the base "
                                         "size."};
        case KernelFlag::map_huge_2mb:
            return FlagFloor{.release = {3, 8, 0},
                             .need = FlagNeed::fallback,
                             .word = "MAP_HUGE_2MB",
                             .fallback = "The map gives the error of the kernel. The caller maps pages of the base "
                                         "size."};
        case KernelFlag::map_fixed_no_replace:
            return FlagFloor{.release = {4, 17, 0}, .need = FlagNeed::each_call, .word = "MAP_FIXED_NOREPLACE"};
        case KernelFlag::advise_remove:
            return FlagFloor{.release = {2, 6, 16},
                             .need = FlagNeed::fallback,
                             .word = "MADV_REMOVE",
                             .fallback = "The advice gives the error of the kernel. The range keeps its pages until "
                                         "the unmap."};
        case KernelFlag::advise_huge_page:
            return FlagFloor{.release = {2, 6, 38},
                             .need = FlagNeed::fallback,
                             .word = "MADV_HUGEPAGE, MADV_NOHUGEPAGE",
                             .fallback = "The advice gives the error of the kernel. The range keeps the THP setting "
                                         "of the system."};
        case KernelFlag::advise_dont_dump:
            return FlagFloor{.release = {3, 4, 0},
                             .need = FlagNeed::fallback,
                             .word = "MADV_DONTDUMP",
                             .fallback = "The advice gives the error of the kernel. A core dump holds the range."};
        case KernelFlag::advise_free:
            return FlagFloor{.release = {4, 5, 0},
                             .need = FlagNeed::fallback,
                             .word = "MADV_FREE",
                             .fallback = "The advice gives the error of the kernel. The caller releases the range "
                                         "with MADV_DONTNEED."};
        case KernelFlag::advise_dont_need_locked:
            return FlagFloor{.release = {5, 18, 0},
                             .need = FlagNeed::fallback,
                             .word = "MADV_DONTNEED_LOCKED",
                             .fallback = "The decommit of the page source gives a refusal with einval for a range "
                                         "that a lock holds, as after mlockall. The range keeps its frames and its "
                                         "bytes."};
        case KernelFlag::advise_wipe_on_fork:
            return FlagFloor{.release = {4, 14, 0},
                             .need = FlagNeed::fallback,
                             .word = "MADV_WIPEONFORK",
                             .fallback = "The advice gives the error of the kernel. A child process gets a copy of "
                                         "the range."};
        case KernelFlag::advise_populate_read:
            return FlagFloor{.release = {5, 14, 0},
                             .need = FlagNeed::fallback,
                             .word = "MADV_POPULATE_READ",
                             .fallback = "The mint of a locked mapping refuses each descriptor of a C library, "
                                         "because it cannot test that the pages come back after a discard."};
        case KernelFlag::advise_populate_write:
            return FlagFloor{.release = {5, 14, 0},
                             .need = FlagNeed::fallback,
                             .word = "MADV_POPULATE_WRITE",
                             .fallback = "The populate door gives einval. The prefault of the warden writes a "
                                         "warning, and the first write of each page faults it in. The populate of "
                                         "the page source faults in each page with an atomic or of zero."};
        case KernelFlag::advise_collapse:
            return FlagFloor{.release = {6, 1, 0},
                             .need = FlagNeed::fallback,
                             .word = "MADV_COLLAPSE",
                             .fallback = "The collapse door gives einval, and the collapse of the page source gives "
                                         "the base pages. The range keeps its pages of the base size until the THP "
                                         "daemon collapses them."};
        case KernelFlag::advise_guard_install:
            return FlagFloor{.release = {6, 13, 0},
                             .need = FlagNeed::fallback,
                             .word = "MADV_GUARD_INSTALL",
                             .fallback = "A range whose unmap the kernel refused gives its frames back with "
                                         "MADV_DONTNEED. A late read of the range then gives zero, and no fault."};
        case KernelFlag::lock_on_fault:
            return FlagFloor{.release = {4, 4, 0},
                             .need = FlagNeed::fallback,
                             .word = "MLOCK_ONFAULT",
                             .fallback = "The lock gives the error of the kernel. The caller locks the range with "
                                         "mlock, which faults in each page."};
        case KernelFlag::memory_policy_bind:
            return FlagFloor{.release = {2, 6, 7}, .need = FlagNeed::each_call, .word = "MPOL_BIND, MPOL_MF_STRICT"};
        case KernelFlag::memory_policy_move:
            return FlagFloor{.release = {2, 6, 16}, .need = FlagNeed::each_call, .word = "MPOL_MF_MOVE"};
        case KernelFlag::memory_policy_preferred:
            return FlagFloor{.release = {2, 6, 7},
                             .need = FlagNeed::fallback,
                             .word = "MPOL_PREFERRED, MPOL_INTERLEAVE",
                             .fallback = "The bind of the page source keeps the policy of the thread and gives the "
                                         "unknown placement."};
        case KernelFlag::memory_policy_preferred_many:
            return FlagFloor{.release = {5, 15, 0},
                             .need = FlagNeed::fallback,
                             .word = "MPOL_PREFERRED_MANY",
                             .fallback =
                                 "The bind of the page source asks again with MPOL_PREFERRED. The memory policy "
                                 "door gives the error of the kernel, and the caller asks for the kind "
                                 "preferred."};
        case KernelFlag::futex_private:
            return FlagFloor{.release = {2, 6, 22}, .need = FlagNeed::each_call, .word = "FUTEX_PRIVATE_FLAG"};
        case KernelFlag::futex_wait_bitset:
            return FlagFloor{.release = {2, 6, 25}, .need = FlagNeed::each_call, .word = "FUTEX_WAIT_BITSET"};
        case KernelFlag::sched_batch:
            return FlagFloor{.release = {2, 6, 16},
                             .need = FlagNeed::fallback,
                             .word = "SCHED_BATCH",
                             .fallback = "The scheduling mint gives einval. The thread keeps its policy."};
        case KernelFlag::sched_idle:
            return FlagFloor{.release = {2, 6, 23},
                             .need = FlagNeed::fallback,
                             .word = "SCHED_IDLE",
                             .fallback = "The scheduling mint gives einval. The thread keeps its policy."};
        case KernelFlag::sched_deadline:
            return FlagFloor{.release = {3, 14, 0},
                             .need = FlagNeed::fallback,
                             .word = "SCHED_DEADLINE",
                             .fallback = "The scheduling mint gives the error of the kernel. The thread keeps its "
                                         "policy."};
        case KernelFlag::thp_setting:
            return FlagFloor{.release = {3, 15, 0},
                             .need = FlagNeed::fallback,
                             .word = "PR_SET_THP_DISABLE, PR_GET_THP_DISABLE",
                             .fallback = "The THP door gives einval. The process keeps the THP setting of the "
                                         "system."};
        case KernelFlag::thp_refusal_flags:
            return FlagFloor{.release = {6, 18, 0},
                             .need = FlagNeed::fallback,
                             .word = "PR_THP_DISABLE_EXCEPT_ADVISED",
                             .fallback = "The THP door gives einval and changes nothing. The caller refuses huge "
                                         "pages with no flag."};
        case KernelFlag::rename_no_replace:
            return FlagFloor{.release = {3, 15, 0},
                             .need = FlagNeed::fallback,
                             .word = "RENAME_NOREPLACE",
                             .fallback = "The commit gives the error of the kernel. The caller commits with a "
                                         "rename that can replace the target."};
        case KernelFlag::rename_exchange:
            return FlagFloor{.release = {3, 15, 0},
                             .need = FlagNeed::fallback,
                             .word = "RENAME_EXCHANGE",
                             .fallback = "The log aside door gives the error of the kernel. The damaged log keeps "
                                         "its name."};
        case KernelFlag::perf_close_on_exec:
            return FlagFloor{.release = {3, 14, 0},
                             .need = FlagNeed::fallback,
                             .word = "PERF_FLAG_FD_CLOEXEC",
                             .fallback = "The perf door gives einval. The process has no perf events."};
        case KernelFlag::socket_close_on_exec:
            return FlagFloor{.release = {2, 6, 27}, .need = FlagNeed::each_call, .word = "SOCK_CLOEXEC"};
        case KernelFlag::timestamping:
            return FlagFloor{.release = {2, 6, 30},
                             .need = FlagNeed::fallback,
                             .word = "SO_TIMESTAMPING, SCM_TIMESTAMPING, SIOCSHWTSTAMP",
                             .fallback = "The timestamp door gives the error of the kernel. The caller reads the "
                                         "time of the software."};
        case KernelFlag::max_pacing_rate:
            return FlagFloor{.release = {3, 13, 0},
                             .need = FlagNeed::fallback,
                             .word = "SO_MAX_PACING_RATE",
                             .fallback = "The pacing door gives the error of the kernel. The socket sends with no "
                                         "limit of its rate."};
        case KernelFlag::tcp_congestion:
            return FlagFloor{.release = {2, 6, 13},
                             .need = FlagNeed::fallback,
                             .word = "TCP_CONGESTION",
                             .fallback = "The option door gives enoprotoopt. The socket keeps the congestion "
                                         "control of the system."};
        case KernelFlag::tcp_congestion_info:
            return FlagFloor{.release = {4, 1, 0},
                             .need = FlagNeed::fallback,
                             .word = "TCP_CC_INFO",
                             .fallback = "The option door gives enoprotoopt. The caller reads TCP_INFO only."};
        case KernelFlag::tcp_rto_min_us:
            return FlagFloor{.release = {6, 15, 0},
                             .need = FlagNeed::fallback,
                             .word = "TCP_RTO_MIN_US",
                             .fallback = "The option door gives enoprotoopt. The socket keeps the minimum "
                                         "retransmission time of its route and of the system."};
        case KernelFlag::ring_poll:
            return FlagFloor{.release = {5, 1, 0},
                             .need = FlagNeed::fallback,
                             .word = "IORING_SETUP_IOPOLL, IORING_SETUP_SQPOLL",
                             .fallback = "The ring mint gives the error of the kernel. The caller sets up a ring "
                                         "with fewer flags."};
        case KernelFlag::ring_completion_size:
            return FlagFloor{.release = {5, 5, 0},
                             .need = FlagNeed::fallback,
                             .word = "IORING_SETUP_CQSIZE",
                             .fallback = "The ring mint gives einval. The caller sets up a ring with the count of "
                                         "completions that the kernel gives."};
        case KernelFlag::ring_coop_taskrun:
            return FlagFloor{.release = {5, 19, 0},
                             .need = FlagNeed::fallback,
                             .word = "IORING_SETUP_COOP_TASKRUN",
                             .fallback = "The ring mint gives einval. The caller sets up a ring with fewer flags."};
        case KernelFlag::ring_single_issuer:
            return FlagFloor{.release = {6, 0, 0},
                             .need = FlagNeed::fallback,
                             .word = "IORING_SETUP_SINGLE_ISSUER",
                             .fallback = "The ring mint gives einval. The caller sets up a ring with fewer flags."};
        case KernelFlag::ring_defer_taskrun:
            return FlagFloor{.release = {6, 1, 0},
                             .need = FlagNeed::fallback,
                             .word = "IORING_SETUP_DEFER_TASKRUN",
                             .fallback = "The ring mint gives einval. The caller sets up a ring with fewer flags."};
        case KernelFlag::clock_cpu_time:
            return FlagFloor{.release = {2, 6, 12},
                             .need = FlagNeed::fallback,
                             .word = "CLOCK_PROCESS_CPUTIME_ID, CLOCK_THREAD_CPUTIME_ID",
                             .fallback = "The clock door gives einval. The caller reads CLOCK_MONOTONIC."};
        case KernelFlag::clock_monotonic_raw:
            return FlagFloor{.release = {2, 6, 28},
                             .need = FlagNeed::fallback,
                             .word = "CLOCK_MONOTONIC_RAW",
                             .fallback = "The clock door gives einval. The caller reads CLOCK_MONOTONIC."};
        case KernelFlag::clock_boottime:
            return FlagFloor{.release = {2, 6, 39},
                             .need = FlagNeed::fallback,
                             .word = "CLOCK_BOOTTIME",
                             .fallback = "The clock door gives einval. The caller reads CLOCK_MONOTONIC, which "
                                         "stops while the system sleeps."};
        case KernelFlag::clock_of_descriptor:
            return FlagFloor{.release = {2, 6, 39},
                             .need = FlagNeed::fallback,
                             .word = "FD_TO_CLOCKID",
                             .fallback = "The PTP clock door gives einval. The caller reads CLOCK_REALTIME."};
        case KernelFlag::ptp_clock_caps:
            return FlagFloor{.release = {5, 4, 0},
                             .need = FlagNeed::fallback,
                             .word = "PTP_CLOCK_GETCAPS2",
                             .fallback = "The capability read gives the error of the kernel. The caller uses the "
                                         "clock with no capability of the device."};
        case KernelFlag::bpf_atomics:
            return FlagFloor{.release = kBpfAtomics,
                             .need = FlagNeed::fallback,
                             .word = "BPF_CMPXCHG, BPF_XCHG",
                             .fallback = "The kernel refuses the load of the program. The loader reports that the "
                                         "ring of the program is unavailable, and the process has no such ring."};
        case KernelFlag::bpf_objects:
            return FlagFloor{.release = {4, 10, 0},
                             .need = FlagNeed::fallback,
                             .word = "BPF_MAP_CREATE, BPF_MAP_LOOKUP_ELEM, BPF_MAP_UPDATE_ELEM, BPF_PROG_LOAD, "
                                     "BPF_MAP_TYPE_HASH, BPF_MAP_TYPE_ARRAY, BPF_MAP_TYPE_PERCPU_HASH, "
                                     "BPF_MAP_TYPE_PERCPU_ARRAY, BPF_MAP_TYPE_STACK_TRACE, BPF_MAP_TYPE_LRU_HASH",
                             .fallback = "The bpf door gives the error of the kernel. The loader reports the facade "
                                         "unavailable, and the process has no such facade."};
        case KernelFlag::bpf_type_info:
            return FlagFloor{.release = {4, 18, 0},
                             .need = FlagNeed::fallback,
                             .word = "BPF_BTF_LOAD",
                             .fallback = "The bpf door gives the error of the kernel. The loader reports the facade "
                                         "unavailable."};
        case KernelFlag::bpf_raw_tracepoint:
            return FlagFloor{.release = {4, 17, 0},
                             .need = FlagNeed::fallback,
                             .word = "BPF_RAW_TRACEPOINT_OPEN",
                             .fallback = "The bpf door gives the error of the kernel. The program does not attach."};
        case KernelFlag::bpf_many_functions:
            return FlagFloor{.release = {5, 18, 0},
                             .need = FlagNeed::fallback,
                             .word = "BPF_LINK_CREATE, BPF_TRACE_KPROBE_MULTI",
                             .fallback = "The sense hub loads one tracepoint program for each system call."};
        case KernelFlag::bpf_traced_functions:
            return FlagFloor{.release = {7, 2, 10},
                             .need = FlagNeed::fallback,
                             .word = "BPF_LINK_CREATE, BPF_TRACE_FENTRY_MULTI",
                             .fallback = "The sense hub loads one tracepoint program for each system call."};
        case KernelFlag::bpf_skipped_runs:
            return FlagFloor{.release = {6, 7, 0},
                             .need = FlagNeed::fallback,
                             .word = "BPF_OBJ_GET_INFO_BY_FD, recursion_misses",
                             .fallback = "The bpf door gives eopnotsupp. The sense hub gives no reading with a bound."};
        case KernelFlag::bpf_test_run:
            return FlagFloor{.release = {4, 12, 0},
                             .need = FlagNeed::fallback,
                             .word = "BPF_PROG_TEST_RUN",
                             .fallback = "The bpf door gives the error of the kernel. The caller reads no value of "
                                         "the program."};
        case KernelFlag::bpf_map_freeze:
            return FlagFloor{.release = {5, 2, 0},
                             .need = FlagNeed::fallback,
                             .word = "BPF_MAP_FREEZE, BPF_F_RDONLY_PROG",
                             .fallback = "The bpf door gives the error of the kernel. The loader reports the facade "
                                         "unavailable."};
        case KernelFlag::bpf_mappable_map:
            return FlagFloor{.release = {5, 5, 0},
                             .need = FlagNeed::fallback,
                             .word = "BPF_F_MMAPABLE",
                             .fallback = "The bpf door gives the error of the kernel. The loader reports the facade "
                                         "unavailable."};
        case KernelFlag::bpf_event_programs:
            return FlagFloor{.release = {4, 17, 0},
                             .need = FlagNeed::fallback,
                             .word = "BPF_PROG_TYPE_TRACEPOINT, BPF_PROG_TYPE_PERF_EVENT, BPF_PROG_TYPE_XDP, "
                                     "BPF_PROG_TYPE_SCHED_CLS, BPF_PROG_TYPE_SOCK_OPS, BPF_PROG_TYPE_SK_MSG, "
                                     "PERF_EVENT_IOC_SET_BPF",
                             .fallback = "The bpf door gives the error of the kernel. The loader reports the facade "
                                         "unavailable."};
        case KernelFlag::bpf_tracing_program:
            return FlagFloor{.release = {5, 5, 0},
                             .need = FlagNeed::fallback,
                             .word = "BPF_PROG_TYPE_TRACING, BPF_TRACE_RAW_TP",
                             .fallback = "The bpf door gives the error of the kernel. The loader reports the facade "
                                         "unavailable."};
        case KernelFlag::bpf_syscall_program:
            return FlagFloor{.release = {5, 14, 0},
                             .need = FlagNeed::fallback,
                             .word = "BPF_PROG_TYPE_SYSCALL",
                             .fallback = "The bpf door gives the error of the kernel. The loader reports the facade "
                                         "unavailable."};
        case KernelFlag::bpf_map_index:
            return FlagFloor{.release = {5, 14, 0},
                             .need = FlagNeed::fallback,
                             .word = "BPF_PSEUDO_MAP_IDX",
                             .fallback = "The bpf door loads no program with a map. The loader reports the release "
                                         "that the maps need, and the process has no such facade."};
        case KernelFlag::memory_file_seals:
            return FlagFloor{
                .release = {3, 17, 0}, .need = FlagNeed::each_call, .word = "MFD_ALLOW_SEALING, F_ADD_SEALS"};
        case KernelFlag::memory_file_no_exec:
            return FlagFloor{.release = {6, 3, 0},
                             .need = FlagNeed::fallback,
                             .word = "MFD_NOEXEC_SEAL",
                             .fallback = "The mint of sealed memory makes the memory with no such seal. A program in "
                                         "the memory can start."};
        case KernelFlag::open_regular_only:
            return FlagFloor{.release = {7, 2, 0},
                             .need = FlagNeed::fallback,
                             .word = "OPENAT2_REGULAR",
                             .fallback = "The open of a file reads the type of the file after the open. The open of "
                                         "a FIFO with no peer waits for its peer, and the open of a device runs its "
                                         "driver."};
        case KernelFlag::close_descriptor_range:
            return FlagFloor{.release = {5, 9, 0},
                             .need = FlagNeed::fallback,
                             .word = "close_range",
                             .fallback = "The child of the start of a program closes each descriptor from 3 up to "
                                         "the soft limit of open files with one close for each."};
        case KernelFlag::auxiliary_vector_call:
            // The kernel 6.4.0 has the word, but its case stood inside the switch
            // of PR_MCE_KILL, so each call gave einval.  6.4.7 and 6.5.0 have it
            // in the right place.
            return FlagFloor{.release = {6, 4, 7},
                             .need = FlagNeed::fallback,
                             .word = "PR_GET_AUXV",
                             .fallback = "The start-up hook reads the auxiliary vector from /proc/self/auxv. A "
                                         "library that opens in a process that is not dumpable gets no entry of the "
                                         "vector, and each of its doors takes a default."};
        case KernelFlag::advise_ranges:
            // Linux 6.13 takes each advice for the calling process, and 6.15 takes
            // the calling thread in place of a descriptor.
            return FlagFloor{.release = {6, 15, 0},
                             .need = FlagNeed::fallback,
                             .word = "PIDFD_SELF_THREAD",
                             .fallback = "The page source gives the frames of many ranges back with one madvise "
                                         "for each range."};
        default:
            break;
    }
    return FlagFloor{};
}

// The verdict of one row for the release RUNNING.
enum class FlagVerdict : std::uint8_t {
    // The release has the word.
    admitted,
    // The release lacks the word, and its door gives the error of the kernel.
    // The caller takes the fallback of the row.
    fallback,
    // The release lacks a word that a door needs in each call.  The start-up
    // check refuses such a release, because minimum_kernel() counts the row.
    refused,
};

// The verdict of the row of FLAG for the release RUNNING.  The patch number
// counts: a release that added a word in a stable patch is newer than the
// release before it.  Complexity: O(1).
[[nodiscard]] constexpr FlagVerdict judge_flag(KernelFlag flag, KernelVersion running) noexcept {
    FlagFloor const row = flag_floor(flag);
    if (!(running < row.release)) {
        return FlagVerdict::admitted;
    }
    return row.need == FlagNeed::fallback ? FlagVerdict::fallback : FlagVerdict::refused;
}

// The verdict of the start-up check for one release text.
enum class KernelVerdict : std::uint8_t {
    admitted,
    too_old,
    unreadable,
};

// The verdict for the release text RELEASE against minimum_kernel().  The
// check reads RELEASE up to its zero, and at most 64 characters, which is the
// length of the release field of uname.  A text that does not start with
// MAJOR.MINOR is unreadable, and so is a part that does not fit in 16 bits.
// A missing patch number, or a patch number that a suffix follows, reads as
// written: "6.1" is 6.1.0, and "7.1.4-202.fc44" is 7.1.4.
[[nodiscard]] KernelVerdict judge_release(char const* release) noexcept;

}  // namespace foundation::os
