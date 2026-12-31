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
#include <foundation/os/Errno.h>
#include <foundation/os/MapWords.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test {

// A system call that a test filters.
enum class FilteredSyscall : std::uint8_t {
    brk,
    futex,
    getrusage,
    madvise,
    mbind,
    mprotect,
    munmap,
    prctl,
    process_madvise,
};

// The signal that ends a process at a call of end_process_at, SIGSYS.
inline constexpr std::uint8_t kFilterSignal = 31;

// The position of an argument of a system call.
enum class CallArgument : std::uint8_t {
    first,
    second,
    third,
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
        case FilteredSyscall::futex:
            return SYS_futex;
        case FilteredSyscall::getrusage:
            return SYS_getrusage;
        case FilteredSyscall::madvise:
            return SYS_madvise;
        case FilteredSyscall::mbind:
            return SYS_mbind;
        case FilteredSyscall::mprotect:
            return SYS_mprotect;
        case FilteredSyscall::munmap:
            return SYS_munmap;
        case FilteredSyscall::prctl:
            return SYS_prctl;
        case FilteredSyscall::process_madvise:
            return SYS_process_madvise;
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

// The registers of the third and of the fifth argument of a call, and of its result.
#if defined(__x86_64__)
inline constexpr std::size_t kThirdArgument = place_of_register(REG_RDX);
inline constexpr std::size_t kFifthArgument = place_of_register(REG_R8);
inline constexpr std::size_t kCallResult = place_of_register(REG_RAX);
#else
inline constexpr std::size_t kThirdArgument = place_of_register(2);
inline constexpr std::size_t kFifthArgument = place_of_register(4);
inline constexpr std::size_t kCallResult = place_of_register(0);
#endif

// The word at the address, in a map of the test or in the record of a handler.
[[nodiscard]] inline std::uint64_t volatile& word_at(std::uint64_t address) noexcept {
    return *__builtin_bit_cast(std::uint64_t volatile*, address);
}

// Does the work of a refused move.  The third and the fifth argument of the call are the
// new count of bytes and the new place, and the register of the result takes the error.
inline void answer_a_move(int /*signal*/, ::siginfo_t* /*info*/, void* context) noexcept {
    namespace os = ::foundation::os;
    std::uint64_t const record = __builtin_bit_cast(std::uint64_t, context);
    RefusedMove const move{.first = word_at(record + kFifthArgument), .bytes = word_at(record + kThirdArgument)};
    word_at(record + kCallResult) =
        ::fixy::wrapping_sub(std::uint64_t{0}, std::uint64_t{static_cast<std::uint16_t>(os::Errno::enomem)});
    MoveTrap& trap = MoveTrap::of_process();
    trap.last = move;
    if (trap.left == RefusedPlace::kept) return;
    CRUCIBLE_FATAL_INVARIANT(::syscall(SYS_munmap, move.first, move.bytes) == 0);
    if (trap.left == RefusedPlace::hole) return;
    CRUCIBLE_FATAL_INVARIANT(::syscall(SYS_mmap, move.first, kForeignBytes, os::kProtectReadWrite,
                                       os::kMapPrivateAnonymous | os::kMapFixedNoReplace, -1, 0)
                             != -1);
    word_at(move.first) = kForeignWord;
}

[[nodiscard]] inline bool refuse_moves(RefusedPlace left) noexcept {
    MoveTrap::of_process().left = left;
    struct ::sigaction action{};
    action.sa_sigaction = answer_a_move;
    action.sa_flags = SA_SIGINFO;
    if (::sigaction(SIGSYS, &action, nullptr) != 0) return false;
    constexpr std::uint32_t kFourthArgument = offsetof(::seccomp_data, args) + 3 * sizeof(std::uint64_t);
    ::sock_filter filter[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(::seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_mremap, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kFourthArgument),
        BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, ::foundation::os::kRemapFixed, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    return install_filter(::sock_fprog{.len = 6, .filter = filter});
}

[[nodiscard]] inline bool holds_foreign_word(RefusedMove move) noexcept { return word_at(move.first) == kForeignWord; }

}  // namespace crucible::test
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
