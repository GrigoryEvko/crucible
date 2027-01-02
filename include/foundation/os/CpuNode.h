#pragma once

// The NUMA node of the CPU of the calling thread, for a path that asks at each call.
//
//   CpuNodeWay            how the calling process reads the node
//   pick_cpu_node_way()   the fastest way of the core
//   read_cpu_node(way)    the number of the node, which can be any number of the kernel
//
// Ways
//   system_door   current_node() of foundation/os/PageSource.h: the getcpu of the vDSO, or the
//                 system call.  Each host has it.  A host that tells no node gives node 0
//   one_word      the instruction RDPID of x86_64.  Linux keeps the CPU in the low 12 bits of the
//                 word and the node above them, and its own getcpu reads the same word
//   RDPID is one instruction that reads no memory.  The getcpu of the vDSO reads its code and its
//   data in two more pages, which are cold after a large copy.  RDTSCP gives the same word, but the
//   kernel can refuse it to a thread (fixy/os/CounterTrap.h).  The segment form of the vDSO for a
//   core with no RDPID reads the descriptor table of the kernel.  On a virtual machine it took
//   1.2 us after a copy of 128 MiB or more.
//
// The thread can run on another node right after the read, so the number only picks a place.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/os/Cpuid.h>
#include <foundation/os/Errno.h>
#include <foundation/os/NumaNode.h>
#include <foundation/os/PageSource.h>

#include <cstdint>

namespace foundation::os {

enum class CpuNodeWay : std::uint32_t {
    system_door = 0,
    one_word = 1,
    // The caller wants no node: each read gives kNoCpuNode.
    none = 2,
};

// A number that no node has.
inline constexpr std::uint32_t kNoCpuNode = 0xFFFFFFFFU;

[[nodiscard]] inline CpuNodeWay pick_cpu_node_way() noexcept {
#if defined(__x86_64__)
    constexpr std::uint32_t kLeafOfFeatures = 7;
    constexpr std::uint32_t kRdpidBit = std::uint32_t{1} << 22;
    if (read_cpuid(0, 0).eax >= kLeafOfFeatures && (read_cpuid(kLeafOfFeatures, 0).ecx & kRdpidBit) != 0) {
        return CpuNodeWay::one_word;
    }
#endif
    return CpuNodeWay::system_door;
}

// The way one_word is only for a core for which pick_cpu_node_way() gave it.  Complexity: O(1).
[[nodiscard]] CRUCIBLE_INLINE std::uint32_t read_cpu_node(CpuNodeWay way) noexcept {
#if defined(__x86_64__)
    if (way == CpuNodeWay::one_word) [[likely]] {
        constexpr int kNodeShift = 12;
        std::uint64_t word = 0;
        // The asm names the instruction, so the unit needs no -mrdpid.
        asm volatile("rdpid %0" : "=r"(word));
        return ::foundation::core::wrapping_narrow<std::uint32_t>(word) >> kNodeShift;
    }
#endif
    if (way == CpuNodeWay::none) return kNoCpuNode;
    return current_node().match([](NumaNodeId found) noexcept { return std::uint32_t{found.raw()}; },
                                [](Errno) noexcept { return std::uint32_t{0}; });
}

}  // namespace foundation::os
