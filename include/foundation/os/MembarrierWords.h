#pragma once

// The argument words of a membarrier call of the barrier of the process of
// foundation/os/ProcessBarrier.h: the command that asks for the commands of the
// kernel, the command that registers the process, and the command that runs a
// barrier on each running thread of the process.
//
// The values are the values of <linux/membarrier.h> on x86_64 and aarch64.
// The door file src/foundation/os/Syscall.cpp compares each one with that
// header, so the door of the barrier includes no header of the kernel.
//
// This header is in the floor layer F0_os of utils/rule-table.txt.

#include <cstdint>

namespace foundation::os {

// The question for the commands that the kernel has (MEMBARRIER_CMD_QUERY).  The
// answer is a set of bits, with the word of each command as its bit.  The call
// waits for nothing and changes nothing.
inline constexpr std::uint32_t kMembarrierQuery = 0;

// A barrier on each running thread of the process, with an interrupt of
// each CPU that runs one (MEMBARRIER_CMD_PRIVATE_EXPEDITED).  The process
// must register for it first.
inline constexpr std::uint32_t kMembarrierPrivateExpedited = 1U << 3;

// The registration of the process for the command above
// (MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED).
inline constexpr std::uint32_t kMembarrierRegisterPrivateExpedited = 1U << 4;

}  // namespace foundation::os
