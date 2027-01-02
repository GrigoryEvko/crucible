#pragma once

// A kernel that refuses, for the tests of the threads with no C library (test/bare/test_bare_threads.cpp).
//
//   refuse_call(call, error)   the kernel gives the error for each such call of this thread, and of the threads that it
//                              starts after
//   claim_real_time_policy()   the kernel tells this thread, and the threads that it starts after, that its policy is
//                              SCHED_FIFO.  The policy itself does not change
//   take_batch_policy()        gives the calling thread the policy SCHED_BATCH, which a thread may take with no right
//   read_policy()              the policy of the calling thread, through a call that claim_real_time_policy() does not
//                              change
//   limit_address_space(bytes) the most addresses that the process can map, or no limit for kNoLimit
//
// A filter of system calls (seccomp) stays until its thread ends.  So a test starts a thread for each fault, and the
// other threads of the process keep their kernel.  qemu user mode has no such filter.

#include <foundation/os/Errno.h>

#include <cstdint>

namespace crucible::test::bare {

enum class RefusedCall : std::uint8_t {
    clone,
    munmap,
    sched_getaffinity,
};

// The words of the policies of <linux/sched.h>.
inline constexpr std::uint32_t kOrdinaryPolicy = 0;
inline constexpr std::uint32_t kBatchPolicy = 3;

inline constexpr std::uint64_t kNoLimit = ~std::uint64_t{0};

// Each function ends the process when the host does not let it act.
void refuse_call(RefusedCall call, ::foundation::os::Errno error) noexcept;
void claim_real_time_policy() noexcept;
void take_batch_policy() noexcept;
[[nodiscard]] std::uint32_t read_policy() noexcept;
void limit_address_space(std::uint64_t bytes) noexcept;

}  // namespace crucible::test::bare
