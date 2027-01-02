#pragma once

// A filter that answers one system call in place of the kernel, for a test of
// a door on a kernel that lacks the call or one of its words.
//
//   filter_call(call)
//       true when the filter is in place.  From then on, a system call of the
//       calling thread with the number and the argument of `call` does not
//       reach the kernel: it gives the error of `call`, or zero for no error.
//       Each other call runs as before.  False when the host refuses a filter,
//       and each call then runs as before.
//   end_process_at(call)
//       true when the filter is in place.  From then on, the first such call ends
//       the process with the signal kFilterSignal, also when an earlier filter
//       gives an error to it.  So a child that ends well made no such call.  False
//       as for filter_call.
//   refuse_ranges_of(bytes)
//       true when the filter is in place.  From then on, the kernel refuses a decommit of a
//       range of the bytes, alone and in a list, and it takes each other range.  False
//       as for filter_call.
//   refuse_moves(left)
//       true when the filter is in place.  From then on, each mremap of the
//       calling thread with MREMAP_FIXED gives enomem, and it leaves at its new
//       place what `left` names.  False as for filter_call.
//   refuse_moves_after<&step>()
//       as refuse_moves with the map that the caller made, and the handler of each such move runs
//       step() first, on the thread of the move.
//   split_ring_calls()
//       true when the filter is in place.  From then on, each first of two calls of the calling
//       thread that enter a ring of io_uring gives eintr and does nothing.  Each second one runs, but
//       of more than one request it submits the first alone and does not wait.  False as for
//       filter_call.
//   count_split_calls()
//       the count of the calls that split_ring_calls answered.
//   refuse_late_wakes()
//       true when the filter is in place.  From then on, each futex wake of the calling thread
//       gives einval, as beside a mutex with priority inheritance that has the address now.  Its
//       waiters wake too, as the ones of an ended word, which left before the wake.  False as for
//       filter_call.
//   count_late_wakes()
//       the count of the wakes that refuse_late_wakes answered.
//   run_before_protects<&step>()
//       true when the filter is in place.  From then on, each mprotect of the calling thread that
//       gives a range the rights to read and write first runs step(bytes) with the size of the
//       range, on that thread.  The step gives an Option of an Errno.  The call gives the error of
//       the step, and it does its work when the step gives none.  False as for filter_call.
//   last_refused_move()
//       the new place of the last move that refuse_moves refused.
//   holds_foreign_word(move)
//       true when the map that came to the place still holds its word.  The read
//       faults when no map is there.
//
// A filter stays until the end of its thread, and each thread and each child
// that the thread starts later has it too.  So a test puts it into a child or into
// a thread of its own.  The filter compares the low 32 bits of the argument.
//
// Before Linux 6.17, the kernel ends the map of the new place before it tests the
// size of a move, and later kernels do so before the last allocations.  Another
// thread can then map memory at the place before the caller reads the error.  The
// filter of refuse_moves sends SIGSYS in place of the call, and the handler does
// the work of the kernel and of the other thread.
//
// The filter is a program of seccomp(2), which the kernel runs before each
// system call.  No door of the base makes one, because the product filters no
// call.

#include <fixy/Core.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FutexWords.h>
#include <foundation/os/MapWords.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test {

// A system call that a test filters.
enum class FilteredSyscall : std::uint8_t {
    brk,
    epoll_pwait,
    futex,
    get_mempolicy,
    getrlimit,
    getrusage,
    io_uring_enter,
    io_uring_setup,
    madvise,
    mbind,
    membarrier,
    mincore,
    mmap,
    move_pages,
    mprotect,
    mremap,
    munmap,
    openat,
    pidfd_getfd,
    prctl,
    process_madvise,
    set_mempolicy,
    statx,
    unshare,
    write,
};

// The signal that ends a process at a call of end_process_at, SIGSYS.
inline constexpr std::uint8_t kFilterSignal = 31;

// The position of an argument of a system call.
enum class CallArgument : std::uint8_t {
    first,
    second,
    third,
    fourth,
    fifth,
    sixth,
};

// The calls that a filter answers, and its answer.
struct FilteredCall final {
    FilteredSyscall call = FilteredSyscall::madvise;
    // The argument that the filter compares, the bits of it that count, and their value in a
    // call that the filter answers.
    CallArgument argument = CallArgument::first;
    std::uint32_t mask = 0xFFFFFFFF;
    std::uint32_t value = 0;
    // The error of each such call, or none for a success with no effect.
    ::fixy::Option<::foundation::os::Errno> error{};
};

// What a refused move leaves at its new place.
enum class RefusedPlace : std::uint8_t {
    // The map that the caller made there.
    kept,
    // No map.
    hole,
    // A map of another thread, which came after the kernel ended the first one.
    foreign,
};

// The new place of a move.
struct RefusedMove final {
    std::uint64_t first = 0;
    std::uint64_t bytes = 0;
};

// The state of the handler of a refused move.  The signal comes to the thread that
// issued the call, before the call returns, so no second thread reads it.
struct MoveTrap final {
    RefusedPlace left = RefusedPlace::kept;
    RefusedMove last{};

    // The one trap of the process.
    [[nodiscard]] static MoveTrap& of_process() noexcept {
        static constinit MoveTrap trap{};
        return trap;
    }
};

[[nodiscard]] inline RefusedMove last_refused_move() noexcept { return MoveTrap::of_process().last; }

// The state of the handler of split_ring_calls, which one thread uses, as for MoveTrap.
struct RingCallTrap final {
    std::uint32_t split = 0;

    // The one trap of the process.
    [[nodiscard]] static RingCallTrap& of_process() noexcept {
        static constinit RingCallTrap trap{};
        return trap;
    }
};

[[nodiscard]] inline std::uint32_t count_split_calls() noexcept { return RingCallTrap::of_process().split; }

// The state of the handler of refuse_late_wakes, which one thread uses, as for MoveTrap.  Another
// thread reads the count after the join of that one.
struct LateWakeTrap final {
    std::uint32_t refused = 0;

    // The one trap of the process.
    [[nodiscard]] static LateWakeTrap& of_process() noexcept {
        static constinit LateWakeTrap trap{};
        return trap;
    }
};

[[nodiscard]] inline std::uint32_t count_late_wakes() noexcept { return LateWakeTrap::of_process().refused; }

// The word that the foreign map holds in its first bytes, and the bytes of that map:
// one page of each size of a page.
inline constexpr std::uint64_t kForeignWord = 0x6A09E667F3BCC909;
inline constexpr std::uint64_t kForeignBytes = std::uint64_t{64} << 10;

}  // namespace crucible::test

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[answers-one-system-call]: the test gives the answer of a kernel that lacks a call")
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stddef.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

namespace crucible::test {

// Puts the program in front of the system calls of the calling thread.
[[nodiscard]] inline bool install_filter(::sock_fprog const& program) noexcept {
    return ::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 && ::prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0;
}

// The number of a call that a test filters.
[[nodiscard]] constexpr std::uint32_t number_of(FilteredSyscall call) noexcept {
    switch (call) {
        case FilteredSyscall::brk:
            return SYS_brk;
        case FilteredSyscall::epoll_pwait:
            return SYS_epoll_pwait;
        case FilteredSyscall::futex:
            return SYS_futex;
        case FilteredSyscall::get_mempolicy:
            return SYS_get_mempolicy;
        case FilteredSyscall::getrlimit:
            return SYS_getrlimit;
        case FilteredSyscall::getrusage:
            return SYS_getrusage;
        case FilteredSyscall::io_uring_enter:
            return SYS_io_uring_enter;
        case FilteredSyscall::io_uring_setup:
            return SYS_io_uring_setup;
        case FilteredSyscall::madvise:
            return SYS_madvise;
        case FilteredSyscall::mbind:
            return SYS_mbind;
        case FilteredSyscall::membarrier:
            return SYS_membarrier;
        case FilteredSyscall::mincore:
            return SYS_mincore;
        case FilteredSyscall::mmap:
            return SYS_mmap;
        case FilteredSyscall::move_pages:
            return SYS_move_pages;
        case FilteredSyscall::mprotect:
            return SYS_mprotect;
        case FilteredSyscall::mremap:
            return SYS_mremap;
        case FilteredSyscall::munmap:
            return SYS_munmap;
        case FilteredSyscall::openat:
            return SYS_openat;
        case FilteredSyscall::pidfd_getfd:
            return SYS_pidfd_getfd;
        case FilteredSyscall::prctl:
            return SYS_prctl;
        case FilteredSyscall::process_madvise:
            return SYS_process_madvise;
        case FilteredSyscall::set_mempolicy:
            return SYS_set_mempolicy;
        case FilteredSyscall::statx:
            return SYS_statx;
        case FilteredSyscall::unshare:
            return SYS_unshare;
        case FilteredSyscall::write:
            return SYS_write;
        default:
            break;
    }
    ::foundation::core::unreachable();
}

// Puts a filter in place that gives the answer to each call of `call`.
[[nodiscard]] inline bool answer_call(FilteredCall const& call, std::uint32_t answer) noexcept {
    std::uint32_t const number = number_of(call.call);
    constexpr std::uint32_t kFirstArgument = offsetof(::seccomp_data, args);
    constexpr std::uint32_t kArgumentBytes = sizeof(std::uint64_t);
    std::uint32_t const place = kFirstArgument + kArgumentBytes * static_cast<std::uint32_t>(call.argument);
    ::sock_filter filter[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(::seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, number, 0, 4),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, place),
        BPF_STMT(BPF_ALU | BPF_AND | BPF_K, call.mask),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, call.value, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, answer),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    return install_filter(::sock_fprog{.len = 7, .filter = filter});
}

[[nodiscard]] inline bool filter_call(FilteredCall const& call) noexcept {
    auto const error =
        call.error.match([](::foundation::os::Errno refused) noexcept { return static_cast<std::uint32_t>(refused); },
                         []() noexcept { return std::uint32_t{0}; });
    return answer_call(call, SECCOMP_RET_ERRNO | error);
}

[[nodiscard]] inline bool end_process_at(FilteredCall const& call) noexcept {
    return answer_call(call, SECCOMP_RET_KILL_PROCESS);
}

// The call for many ranges stops with no range given back, so the page source asks for each range
// alone, and the second filter refuses the ones of the bytes.
[[nodiscard]] inline bool refuse_ranges_of(std::uint32_t bytes) noexcept {
    auto const refused = ::fixy::some(::foundation::os::Errno::enomem);
    return filter_call({.call = FilteredSyscall::process_madvise, .mask = 0, .error = refused})
        && filter_call(
               {.call = FilteredSyscall::madvise, .argument = CallArgument::second, .value = bytes, .error = refused});
}

// The place of a register in the record that the kernel gives a handler.
[[nodiscard]] constexpr std::size_t place_of_register(std::size_t number) noexcept {
#if defined(__x86_64__)
    return offsetof(::ucontext_t, uc_mcontext.gregs) + number * sizeof(std::uint64_t);
#else
    return offsetof(::ucontext_t, uc_mcontext.regs) + number * sizeof(std::uint64_t);
#endif
}

// The place of the register of an argument of a call, and the place of its result.
#if defined(__x86_64__)
[[nodiscard]] constexpr std::size_t place_of_argument(CallArgument argument) noexcept {
    switch (argument) {
        case CallArgument::first:
            return place_of_register(REG_RDI);
        case CallArgument::second:
            return place_of_register(REG_RSI);
        case CallArgument::third:
            return place_of_register(REG_RDX);
        case CallArgument::fourth:
            return place_of_register(REG_R10);
        case CallArgument::fifth:
            return place_of_register(REG_R8);
        case CallArgument::sixth:
            return place_of_register(REG_R9);
        default:
            break;
    }
    ::foundation::core::unreachable();
}
inline constexpr std::size_t kCallResult = place_of_register(REG_RAX);
#else
[[nodiscard]] constexpr std::size_t place_of_argument(CallArgument argument) noexcept {
    return place_of_register(static_cast<std::size_t>(argument));
}
inline constexpr std::size_t kCallResult = place_of_register(0);
#endif

// The word at the address, in a map of the test or in the record of a handler.
[[nodiscard]] inline std::uint64_t volatile& word_at(std::uint64_t address) noexcept {
    return *__builtin_bit_cast(std::uint64_t volatile*, address);
}

// The word that a call gives for an error.
[[nodiscard]] constexpr std::uint64_t word_of_error(std::uint64_t number) noexcept {
    return ::fixy::wrapping_sub(std::uint64_t{0}, number);
}

// The handler of the signal that comes in place of a call.  Answer gets the address of the record with
// the registers of the call, and it writes the result there.
template <void (*Answer)(std::uint64_t record) noexcept>
void answer_in_a_handler(int /*signal*/, ::siginfo_t* /*info*/, void* context) noexcept {
    Answer(__builtin_bit_cast(std::uint64_t, context));
}

// Makes Answer the answer of each call that a filter traps.  True when the kernel took the handler.
template <void (*Answer)(std::uint64_t record) noexcept>
[[nodiscard]] bool answer_trapped_calls() noexcept {
    struct ::sigaction action{};
    action.sa_sigaction = answer_in_a_handler<Answer>;
    action.sa_flags = SA_SIGINFO;
    return ::sigaction(SIGSYS, &action, nullptr) == 0;
}

// Issues a call of a handler, which its filter lets through.
template <class... Words>
[[nodiscard]] long issue_past_filter(long number, Words... words) noexcept {
    return ::syscall(number, words...);
}

// Does the work of a refused move.  The third and the fifth argument of the call are the
// new count of bytes and the new place, and the register of the result takes the error.
inline void answer_a_move(std::uint64_t record) noexcept {
    namespace os = ::foundation::os;
    RefusedMove const move{.first = word_at(record + place_of_argument(CallArgument::fifth)),
                           .bytes = word_at(record + place_of_argument(CallArgument::third))};
    word_at(record + kCallResult) = word_of_error(static_cast<std::uint16_t>(os::Errno::enomem));
    MoveTrap& trap = MoveTrap::of_process();
    trap.last = move;
    if (trap.left == RefusedPlace::kept) return;
    CRUCIBLE_FATAL_INVARIANT(issue_past_filter(SYS_munmap, move.first, move.bytes) == 0);
    if (trap.left == RefusedPlace::hole) return;
    CRUCIBLE_FATAL_INVARIANT(issue_past_filter(SYS_mmap, move.first, kForeignBytes, os::kProtectReadWrite,
                                               os::kMapPrivateAnonymous | os::kMapFixedNoReplace, -1, 0)
                             != -1);
    word_at(move.first) = kForeignWord;
}

// Traps each call that moves pages to a fixed place.
template <void (*Answer)(std::uint64_t record) noexcept>
[[nodiscard]] bool trap_moves(RefusedPlace left) noexcept {
    MoveTrap::of_process().left = left;
    return answer_trapped_calls<Answer>()
        && answer_call({.call = FilteredSyscall::mremap,
                        .argument = CallArgument::fourth,
                        .mask = ::foundation::os::kRemapFixed,
                        .value = ::foundation::os::kRemapFixed},
                       SECCOMP_RET_TRAP);
}

[[nodiscard]] inline bool refuse_moves(RefusedPlace left) noexcept { return trap_moves<answer_a_move>(left); }

template <void (*Step)() noexcept>
void answer_a_move_after(std::uint64_t record) noexcept {
    Step();
    answer_a_move(record);
}

template <void (*Step)() noexcept>
[[nodiscard]] bool refuse_moves_after() noexcept {
    return trap_moves<answer_a_move_after<Step>>(RefusedPlace::kept);
}

// The bytes of a signal mask.  The kernel reads them only with a mask, so they mark the call of the
// handler, which the filter lets through.
inline constexpr std::uint64_t kMarkOfTheHandler = 8;

// Answers a call that enters a ring (split_ring_calls).
inline void answer_a_ring_call(std::uint64_t record) noexcept {
    std::uint64_t const queued = word_at(record + place_of_argument(CallArgument::second));
    std::uint64_t waits = word_at(record + place_of_argument(CallArgument::third));
    std::uint64_t flags = word_at(record + place_of_argument(CallArgument::fourth));
    word_at(record + kCallResult) = word_of_error(static_cast<std::uint16_t>(::foundation::os::Errno::eintr));
    if (RingCallTrap::of_process().split++ % 2 == 0) return;
    // A call that did not take each request gives their count and does not wait.
    if (queued > 1) waits = flags = 0;
    long const taken =
        issue_past_filter(SYS_io_uring_enter, std::uint64_t{word_at(record + place_of_argument(CallArgument::first))},
                          queued > 1 ? std::uint64_t{1} : queued, waits, flags, std::uint64_t{0}, kMarkOfTheHandler);
    // A call that gives an error counts as interrupted, and the ring calls again.
    if (taken >= 0) word_at(record + kCallResult) = ::fixy::wrapping_narrow<std::uint64_t>(taken);
}

[[nodiscard]] inline bool split_ring_calls() noexcept {
    return answer_trapped_calls<answer_a_ring_call>()
        && answer_call({.call = FilteredSyscall::io_uring_enter, .argument = CallArgument::sixth}, SECCOMP_RET_TRAP);
}

// Answers a futex wake (refuse_late_wakes).  The handler wakes the waiters with a second operation,
// which has the same effect and which the filter lets through (FUTEX_WAKE_BITSET_PRIVATE).
inline void answer_a_late_wake(std::uint64_t record) noexcept {
    constexpr std::uint32_t kWakeBitsetPrivate = 10U | 128U;
    constexpr std::uint32_t kEachWaiter = 0x7FFFFFFF;
    constexpr std::uint64_t kUnused = 0;
    word_at(record + kCallResult) = word_of_error(static_cast<std::uint16_t>(::foundation::os::Errno::einval));
    ++LateWakeTrap::of_process().refused;
    long const woken =
        issue_past_filter(SYS_futex, std::uint64_t{word_at(record + place_of_argument(CallArgument::first))},
                          kWakeBitsetPrivate, kEachWaiter, kUnused, kUnused, ::foundation::os::kFutexBitsetMatchAny);
    CRUCIBLE_FATAL_INVARIANT(woken >= 0);
}

[[nodiscard]] inline bool refuse_late_wakes() noexcept {
    return answer_trapped_calls<answer_a_late_wake>()
        && answer_call({.call = FilteredSyscall::futex,
                        .argument = CallArgument::second,
                        .value = ::foundation::os::kFutexWakePrivate},
                       SECCOMP_RET_TRAP);
}

// Answers a call that gives a range the rights to read and write (run_before_protects).  The handler
// does the work with a second call, which has the same effect with no key and which the filter lets
// through (pkey_mprotect).
template <auto Step>
void answer_a_protect(std::uint64_t record) noexcept {
    constexpr long kNoKey = -1;
    std::uint64_t const bytes = word_at(record + place_of_argument(CallArgument::second));
    for (::foundation::os::Errno const refused : Step(::foundation::core::ByteCount{std::size_t{bytes}})) {
        word_at(record + kCallResult) = word_of_error(static_cast<std::uint16_t>(refused));
        return;
    }
    long const answer =
        issue_past_filter(SYS_pkey_mprotect, std::uint64_t{word_at(record + place_of_argument(CallArgument::first))},
                          bytes, ::foundation::os::kProtectReadWrite, kNoKey);
    CRUCIBLE_FATAL_INVARIANT(answer == 0);
    word_at(record + kCallResult) = 0;
}

template <auto Step>
[[nodiscard]] bool run_before_protects() noexcept {
    return answer_trapped_calls<answer_a_protect<Step>>()
        && answer_call({.call = FilteredSyscall::mprotect,
                        .argument = CallArgument::third,
                        .value = ::foundation::os::kProtectReadWrite},
                       SECCOMP_RET_TRAP);
}

[[nodiscard]] inline bool holds_foreign_word(RefusedMove move) noexcept { return word_at(move.first) == kForeignWord; }

}  // namespace crucible::test
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
