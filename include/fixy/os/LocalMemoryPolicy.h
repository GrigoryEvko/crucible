#pragma once

// The memory policy MPOL_LOCAL for the calling thread, for a part of its life.
//
//   join_local_memory_policy(init, nodes, user)   the calling thread gets the policy for the
//                                                 user, and the answer tells what happened
//   hand_over_local_memory_policy(from, to)       gives the use of one user to another one
//   leave_local_memory_policy(user)               ends the use.  The last user of the thread
//                                                 gives the default policy back
//   memory_policy_of(user)                        the answer for the user on this thread
//
// Use
//   A kernel with more than one memory node scans the memory of a process, to learn which node
//   uses each page (kernel.numa_balancing).  It scans in a thread of the process, for some
//   milliseconds at a time.  The scan passes over each range that has no policy of its own when
//   the thread has one (vma_policy_mof of mm/mempolicy.c of Linux).  MPOL_LOCAL puts each page
//   where a thread with no policy puts it, so only the scan changes.
//
// What stays
//   Another thread with no policy still scans, and the next touch of a page that it marked is a
//   fault, also of this thread.  The kernel no longer moves pages because this thread is on
//   another node.
//
// Policy of the program
//   A policy that the program or numactl gave the thread stays.  The join then changes nothing.
//   When the program changes the policy after the join, the end leaves that policy as it is.  The
//   door cannot tell its own MPOL_LOCAL from one that the program set after the join, and it ends
//   both.
//
// Users
//   A thread can have many users at one time, such as its open sessions, and they end in any
//   order.  The door keeps the set of the users of each thread, so an end on a thread that has
//   no such user changes nothing, and a second end changes nothing.  A thread that ends takes its
//   policy and its set with it.
//
// Threads and programs that the thread starts
//   The kernel gives each new thread and each program the policy of its starter.  The child of a
//   fork gets the default policy back (run_in_fork_child of fixy/os/ThreadTasks.h).  A thread
//   that the thread starts after the join keeps MPOL_LOCAL, and so does a program from
//   posix_spawn or vfork, which run no hook of a fork.
//
// Refusal
//   A kernel with no memory nodes and a filter of system calls refuse the calls.  The preset
//   filter of Docker does so for a container with no CAP_SYS_NICE.  The answer is then refused,
//   and the thread works as before.
//
// This header is in the layer X3_os of utils/rule-table.txt.  The bodies are in
// src/fixy/os/ThreadTasks.cpp, because the end of a use and the child of a fork have no
// context, and that file holds the keys for such acts.  The calls are the ones of
// fixy/os/NumaPlacement.h, which reads and sets each policy of a thread.

#include <fixy/atoms/Syscall.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>

namespace fixy::thread {

// What a join did (the use, the policy of the program and the refusal).
enum class MemoryPolicyAnswer : std::uint8_t {
    // The user has no use on this thread.
    not_joined,
    // The thread has MPOL_LOCAL from this door.
    local,
    // The thread has a policy of its own, which stays.
    own_policy,
    // The host has one memory node, so the kernel does not scan, and the door makes no call.
    one_node,
    // The kernel or a filter refused a call.
    refused,
};

// The number of the memory nodes of the host.
struct MemoryNodeCountTag {};
using MemoryNodeCount = ::foundation::core::Id<MemoryNodeCountTag, std::uint32_t>;

// One user of the policy on a thread.  The caller numbers its users, such as with the index of the slot of a
// session.  A table of 64 sessions leaves one number for a session that has no slot yet.
inline constexpr std::size_t kMemoryPolicyUsers = 65;
using MemoryPolicyUser = ::foundation::core::Index<kMemoryPolicyUsers>;

// A context that can change the policy of its thread: it registers the hook of a fork, and its row
// admits the two calls.
template <class Ctx>
concept CtxChangesMemoryPolicy =
    CtxRegistersForkHooks<Ctx> && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::get_mempolicy, Ctx>
    && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::set_mempolicy, Ctx>;

namespace detail {

[[nodiscard]] MemoryPolicyAnswer join_local_memory_policy_(MemoryNodeCount nodes, MemoryPolicyUser user) noexcept;

// Forgets the answer of the last join of the calling thread, between two bodies of a thread that
// runs more than one (fixy/os/ParkedThreads.h).  A use that a body left has a system call behind
// it, and such a thread runs no second body.
void forget_policy_answer_() noexcept;

}  // namespace detail

// Gives the calling thread MPOL_LOCAL for the user when it has the default policy.  Complexity: at
// most two system calls, and none on a host with one node.
template <CtxChangesMemoryPolicy Ctx>
[[nodiscard]] MemoryPolicyAnswer join_local_memory_policy(Ctx const& /*init*/, MemoryNodeCount nodes,
                                                          MemoryPolicyUser user) noexcept {
    return detail::join_local_memory_policy_(nodes, user);
}

// Gives the use of `from` on the calling thread to `to`, such as after a session got its slot.  It changes
// nothing when `from` has no use.  Complexity: O(1), with no system call.
void hand_over_local_memory_policy(MemoryPolicyUser from, MemoryPolicyUser to) noexcept;

// Ends the use of the user on the calling thread.  Complexity: no system call while the thread has
// another user, and else at most two.
void leave_local_memory_policy(MemoryPolicyUser user) noexcept;

// The answer of the last join of the calling thread, or not_joined for a user that has no use while the
// thread has MPOL_LOCAL.  Complexity: O(1), with no system call.
[[nodiscard]] MemoryPolicyAnswer memory_policy_of(MemoryPolicyUser user) noexcept;

}  // namespace fixy::thread
