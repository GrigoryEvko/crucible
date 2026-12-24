#pragma once

// The barrier of the process: a full barrier on each running thread of the process, which one
// thread asks the kernel for (membarrier(2) with MEMBARRIER_CMD_PRIVATE_EXPEDITED).
//
//   register_process_barrier()  a ProcessBarrier, or the Errno of a kernel that refuses the
//                               registration
//   barrier.run()               the barrier
//
// Use
//   It is the heavy side of a store-load order between two threads.  The light side is a
//   barrier of the compiler alone, so a thread on a hot path runs no fence and no locked
//   instruction (fixy/concurrent/AsymmetricFence.h).
//
// Barrier
//   run() returns after each CPU that runs a thread of the process passed a full memory
//   barrier.  A thread that does not run passes one at its next switch into the process.  So a
//   store that any thread of the process made before the call is visible to a load of the
//   caller after it, or a load of that thread after the call reads each store that the caller
//   made before it.  The cost is one system call and one interrupt of each CPU that runs a
//   thread of the process, some microseconds, paid by the caller alone.
//
// Registration
//   The kernel runs the expedited command only for a process that registered for it
//   (MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED).  A process-wide state of the source file
//   records the registration, and a later call issues no system call.  A second registration
//   changes nothing, so two threads that race both register, and both succeed.  A child of
//   fork() keeps the registration of its parent, because the kernel copies it with the address
//   space.  The state of a child is a copy too, so the two agree.  The manual of the kernel
//   does not state it.  Linux 7.2 behaves so, and test_os_process_barrier runs the case on the
//   kernel of the host.
//
// Kernel floor
//   membarrier came in 4.3, and its expedited command and that registration came in 4.14.  The
//   call is a feature call of foundation/os/KernelFloor.h: an older kernel gives enosys, and a
//   seccomp filter can give eperm or enosys.  The caller then takes a fence on each side, or
//   it does without the light side.

#include <foundation/ByteSeal.h>
#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>

namespace foundation::os {

namespace detail {

// The one maker of a ProcessBarrier, which only the door file defines.
class ProcessBarrierDoor;

}  // namespace detail

// The proof that the process registered for the barrier.  Only the registration builds one.
// The proof holds no resource, so a copy of it is permitted.
class ProcessBarrier final {
public:
    // Runs a barrier on each running thread of the process (the barrier).  The process is
    // registered, so the kernel refuses no call, and a refusal ends the process.
    // Complexity: one system call, and one interrupt of each CPU that runs a thread of the
    // process.
    void run() const noexcept;

private:
    constexpr ProcessBarrier() noexcept {}

    friend class detail::ProcessBarrierDoor;

    // A copy of bytes builds no proof (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Registers the process one time, and gives the proof of the barrier, or the Errno of a kernel
// that refuses the registration (the kernel floor).
[[nodiscard]] ::foundation::core::Result<ProcessBarrier, Errno> register_process_barrier() noexcept;

}  // namespace foundation::os
