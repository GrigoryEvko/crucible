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
//
// A filter stays until the end of the process, and each thread and each child
// that the thread starts later has it too.  So a test puts it into a child of
// its own.  The filter compares the low 32 bits of the argument.
//
// The filter is a program of seccomp(2), which the kernel runs before each
// system call.  No door of the base makes one, because the product filters no
// call.

#include <fixy/Core.h>
#include <foundation/Quarantine.h>
#include <foundation/os/Errno.h>

#include <cstdint>

namespace crucible::test {

// A system call that a test filters.
enum class FilteredSyscall : std::uint8_t {
    madvise,
    prctl,
};

// The position of an argument of a system call.
enum class CallArgument : std::uint8_t {
    first,
    second,
    third,
};

// The calls that a filter answers, and its answer.
struct FilteredCall final {
    FilteredSyscall call = FilteredSyscall::madvise;
    // The argument that the filter compares, and the value of a call that it
    // answers.
    CallArgument argument = CallArgument::first;
    std::uint32_t value = 0;
    // The error of each such call, or none for a success with no effect.
    ::fixy::Option<::foundation::os::Errno> error{};
};

}  // namespace crucible::test

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[answers-one-system-call]: the test gives the answer of a kernel that lacks a call")
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <sys/prctl.h>
#include <sys/syscall.h>

namespace crucible::test {

[[nodiscard]] inline bool filter_call(FilteredCall const& call) noexcept {
    std::uint32_t const number = call.call == FilteredSyscall::madvise ? SYS_madvise : SYS_prctl;
    constexpr std::uint32_t kFirstArgument = offsetof(::seccomp_data, args);
    constexpr std::uint32_t kArgumentBytes = sizeof(std::uint64_t);
    std::uint32_t const place = kFirstArgument + kArgumentBytes * static_cast<std::uint32_t>(call.argument);
    auto const error =
        call.error.match([](::foundation::os::Errno refused) noexcept { return static_cast<std::uint32_t>(refused); },
                         []() noexcept { return std::uint32_t{0}; });
    ::sock_filter filter[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(::seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, number, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, place),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, call.value, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | error),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    ::sock_fprog program{.len = 6, .filter = filter};
    return ::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 && ::prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0;
}

}  // namespace crucible::test
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
