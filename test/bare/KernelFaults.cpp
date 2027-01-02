// The filters and the limits of test/bare/KernelFaults.h.

#include "KernelFaults.h"

#include <foundation/Quarantine.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[kernel-faults]: a test gives a thread a kernel that refuses a call, through a filter of system calls and a raw signal handler")

#include <asm/unistd.h>
#include <linux/filter.h>
#include <linux/prctl.h>
#include <linux/sched.h>
#include <linux/seccomp.h>

namespace crucible::test::bare {

namespace {

// One system call, with the raw answer of the kernel.
long issue(long number, std::uint64_t first, std::uint64_t second = 0, std::uint64_t third = 0,
           std::uint64_t fourth = 0, std::uint64_t fifth = 0) noexcept {
#if defined(__x86_64__)
    long answer = number;
    register std::uint64_t in_fourth asm("r10") = fourth;
    register std::uint64_t in_fifth asm("r8") = fifth;
    asm volatile("syscall"
                 : "+a"(answer)
                 : "D"(first), "S"(second), "d"(third), "r"(in_fourth), "r"(in_fifth)
                 : "rcx", "r11", "memory");
    return answer;
#elif defined(__aarch64__)
    register long call asm("x8") = number;
    register std::uint64_t answer asm("x0") = first;
    register std::uint64_t in_second asm("x1") = second;
    register std::uint64_t in_third asm("x2") = third;
    register std::uint64_t in_fourth asm("x3") = fourth;
    register std::uint64_t in_fifth asm("x4") = fifth;
    asm volatile("svc 0"
                 : "+r"(answer)
                 : "r"(call), "r"(in_second), "r"(in_third), "r"(in_fourth), "r"(in_fifth)
                 : "memory", "cc");
    return ::foundation::core::wrapping_narrow<long>(answer);
#endif
}

template <class T>
[[nodiscard]] std::uint64_t address_of(T const& object) noexcept {
    return __builtin_bit_cast(std::uint64_t, __builtin_addressof(object));
}

void demand(long answer, ::foundation::core::TextView step) noexcept {
    if (answer != 0) ::foundation::core::fatal("bare: the host refused the step {} with {}", step, answer);
}

// Gives one system call of this thread an answer of the filter.  Each other call goes to the kernel.
void answer_call(std::uint32_t number, std::uint32_t answer) noexcept {
    ::sock_filter steps[] = {
        {BPF_LD | BPF_W | BPF_ABS, 0, 0, offsetof(::seccomp_data, nr)},
        {BPF_JMP | BPF_JEQ | BPF_K, 0, 1, number},
        {BPF_RET | BPF_K, 0, 0, answer},
        {BPF_RET | BPF_K, 0, 0, SECCOMP_RET_ALLOW},
    };
    ::sock_fprog const program{sizeof(steps) / sizeof(steps[0]), steps};
    demand(issue(__NR_prctl, PR_SET_NO_NEW_PRIVS, 1), "no new rights");
    demand(issue(__NR_seccomp, SECCOMP_SET_MODE_FILTER, 0, address_of(program)), "filter");
}

[[nodiscard]] std::uint32_t number_of(RefusedCall call) noexcept {
    switch (call) {
        case RefusedCall::clone:
            return __NR_clone;
        case RefusedCall::munmap:
            return __NR_munmap;
        case RefusedCall::sched_getaffinity:
        default:
            return __NR_sched_getaffinity;
    }
}

// The places of the registers in the record that the kernel gives a handler, in words of 8 bytes: the second argument
// of the call and its answer (struct ucontext of <asm/ucontext.h>).
#if defined(__x86_64__)
constexpr std::size_t kSecondArgument = 14;
constexpr std::size_t kAnswer = 18;
#elif defined(__aarch64__)
constexpr std::size_t kSecondArgument = 24;
constexpr std::size_t kAnswer = 23;
#endif

// Answers a trapped sched_getattr with the policy SCHED_FIFO.  The policy is the second word of 32 bits of the record
// that the caller gave.
void answer_with_real_time(int, void*, std::uint64_t* registers) noexcept {
    auto* const attributes = __builtin_bit_cast(std::uint32_t*, registers[kSecondArgument]);
    attributes[1] = SCHED_FIFO;
    registers[kAnswer] = 0;
}

// The record of a handler as the kernel reads it (struct sigaction of <asm/signal.h>).
struct HandlerRecord final {
    void (*handler)(int, void*, std::uint64_t*) noexcept = nullptr;
    std::uint64_t flags = 0;
#if defined(__x86_64__)
    void (*restorer)() noexcept = nullptr;
#endif
    std::uint64_t mask = 0;
};
constexpr int kTrapSignal = 31;  // SIGSYS
constexpr std::uint64_t kWithContext = 4;  // SA_SIGINFO
#if defined(__x86_64__)
constexpr std::uint64_t kWithRestorer = 0x04000000;  // SA_RESTORER
#endif

}  // namespace

#if defined(__x86_64__)
extern "C" void crucible_end_bare_handler() noexcept;
asm(".pushsection .text\n"
    ".type crucible_end_bare_handler, @function\n"
    "crucible_end_bare_handler:\n"
    "  movl $15, %eax\n"
    "  syscall\n"
    ".size crucible_end_bare_handler, . - crucible_end_bare_handler\n"
    ".popsection\n");
#endif

void refuse_call(RefusedCall call, ::foundation::os::Errno error) noexcept {
    answer_call(number_of(call), SECCOMP_RET_ERRNO | static_cast<std::uint32_t>(error));
}

void claim_real_time_policy() noexcept {
#if defined(__x86_64__)
    HandlerRecord const record{.handler = &answer_with_real_time,
                               .flags = kWithContext | kWithRestorer,
                               .restorer = &crucible_end_bare_handler};
#elif defined(__aarch64__)
    HandlerRecord const record{.handler = &answer_with_real_time, .flags = kWithContext};
#endif
    demand(issue(__NR_rt_sigaction, kTrapSignal, address_of(record), 0, sizeof(record.mask)), "handler");
    answer_call(__NR_sched_getattr, SECCOMP_RET_TRAP);
}

void take_batch_policy() noexcept {
    std::int32_t const priority = 0;
    demand(issue(__NR_sched_setscheduler, 0, kBatchPolicy, address_of(priority)), "batch policy");
}

std::uint32_t read_policy() noexcept {
    return ::foundation::core::wrapping_narrow<std::uint32_t>(issue(__NR_sched_getscheduler, 0));
}

void limit_address_space(std::uint64_t bytes) noexcept {
    constexpr std::uint64_t kAddressSpace = 9;  // RLIMIT_AS
    std::uint64_t limits[2]{};
    demand(issue(__NR_prlimit64, 0, kAddressSpace, 0, address_of(limits)), "read of the limit");
    limits[0] = bytes < limits[1] ? bytes : limits[1];
    demand(issue(__NR_prlimit64, 0, kAddressSpace, address_of(limits)), "change of the limit");
}

}  // namespace crucible::test::bare

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
