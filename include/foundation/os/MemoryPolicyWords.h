#pragma once

// The argument words of the memory policy door of fixy/os/NumaPlacement.h:
// the policies of a range and of a thread, and the flags of mbind.
//
// The values are the values of <linux/mempolicy.h> on x86_64 and aarch64.  The
// door file src/foundation/os/Syscall.cpp compares each one with that header,
// so the memory policy door includes no header of the kernel.
//
// This header is in the floor layer F0_os of utils/rule-table.txt.

namespace foundation::os {

// The policy of a thread that has no policy of its own: each page on the node
// of the CPU that first touches it (MPOL_DEFAULT).  It takes no mask.
inline constexpr int kMemoryPolicyDefault = 0;

// The policy that takes each page of a range from the node of the mask, and
// from another node when that node is low on free memory (MPOL_PREFERRED).
// The mask holds one node.
inline constexpr int kMemoryPolicyPreferred = 1;

// The policy that puts each page of a range on a node of the mask (MPOL_BIND).
inline constexpr int kMemoryPolicyBind = 2;

// The policy that puts the pages of a range on the nodes of the mask in turn,
// one page on each node (MPOL_INTERLEAVE).
inline constexpr int kMemoryPolicyInterleave = 3;

// The policy that takes each page from the node of the CPU that first touches
// it, whatever policy the thread has (MPOL_LOCAL).  It takes no mask.
inline constexpr int kMemoryPolicyLocal = 4;

// The policy that takes each page of a range from a node of the mask, and from
// another node only when no node of the mask gives one (MPOL_PREFERRED_MANY).
// Linux 7.2 passes over a node while the kernel thread that frees its memory
// (kswapd) is awake, and it takes the page from a node whose thread sleeps.
// With MPOL_PREFERRED, MPOL_LOCAL and no policy, a page thus comes from a far
// node while the near one has much free memory.  With this policy, the first
// walk of the kernel knows the nodes of the mask alone, so it finds no node that
// sleeps and takes the page from the mask all the same.  A kernel before 5.15
// refuses the word with einval.
//
// It is the wrong policy for a range with MADV_HUGEPAGE.  When the mask has no
// free huge page, its second walk takes a huge page of any node.  For each other
// policy, a fault asks the near node alone for a huge page, and then it takes
// pages of the base size.
inline constexpr int kMemoryPolicyPreferredMany = 5;

// The flag of a policy word that keeps the nodes of the mask as the caller gave
// them, also after a change of the cpuset of the process (MPOL_F_STATIC_NODES).
// It changes the place of no page while the cpuset holds these nodes.  The kernel
// joins no two mappings whose words differ in it.
inline constexpr int kMemoryPolicyStaticNodes = 1 << 15;

// The flag of mbind that fails the call when a page of the range is not on a
// node of the policy after the call (MPOL_MF_STRICT).
inline constexpr unsigned kMemoryPolicyStrict = 1U << 0;

// The flag of mbind that moves each page that only this process maps to a
// node of the policy (MPOL_MF_MOVE).
inline constexpr unsigned kMemoryPolicyMove = 1U << 1;

// The flag of get_mempolicy that reads the policy of the range that holds an
// address, and not the policy of the thread (MPOL_F_ADDR).
inline constexpr unsigned kMemoryPolicyOfAddress = 1U << 1;

}  // namespace foundation::os
