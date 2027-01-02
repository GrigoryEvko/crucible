#pragma once

// The barrier of the process: a full barrier on each running thread of the process, which one
// thread asks the kernel for (membarrier(2) with MEMBARRIER_CMD_PRIVATE_EXPEDITED).
//
//   register_process_barrier()  a ProcessBarrier, or the Errno of a kernel that refuses the
//                               registration
//   register_process_barrier_of_one_thread()
//                               the registration of a process that has one thread, and nothing
//                               for each other process
//   has_process_barrier()       true after a registration that the kernel took
//   find_process_barrier()      a ProcessBarrier after such a registration, or none before it
//   can_register_process_barrier()
//                               true when the kernel names the commands of the barrier
//   barrier.run()               the barrier
//   barrier.try_run()           the barrier, or the Errno of a filter that came later
//   barrier.settle(std::move(closed)), barrier.try_settle(std::move(closed))
//                               the same two for closed gates of foundation/core/RecallGate.h:
//                               the barrier runs behind the close, and each gate comes back
//                               with the last step of its recall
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
//   In a process with one thread, the registration takes about 1 us.  In one with more threads,
//   the kernel waits until each CPU passed through its scheduler, which took 16 to 310 ms.  No
//   signal ends that wait, and the end of the process waits for it too.  So a caller that starts
//   the first thread of a process registers before it.
//
// Registration on another thread
//   A thread that cannot wait so long asks can_register_process_barrier(), which takes one short
//   call, and another thread registers.  The registration publishes its state with a release
//   store, and has_process_barrier() and find_process_barrier() read it with an acquire load.
//   So a thread that finds the barrier can run it.  The answer can still be wrong: a filter of
//   the system calls can permit the question and refuse the registration.  Then no thread ever
//   finds the barrier, and the caller goes on without it.
//
// Process with one thread
//   The call unshare with the flag CLONE_THREAD alone tells it, and it changes nothing.  The one
//   reader of that flag in the kernel is check_unshare_flags() of kernel/fork.c, which refuses it
//   with einval unless thread_group_empty() holds.  The kernel can split no thread from its
//   process, so behind that check no step of the call acts on the flag.
//     no error     one thread
//     einval       more threads
//     other error  a filter refused the call, as the one of a container with eperm or enosys.
//                  Then the folder /proc/self/task answers, which has one link for each thread
//                  and two more.  The read of them takes about 20 us in a young process.  When it
//                  fails too, the count is unknown, and nothing registers.
//   The call names no path, so a tracer that follows the paths of a process does not stop it.
//   Only a thread of the process starts another one in it, and the one thread is in this call.  So
//   no thread can start beside the answer "one thread".  Where another thread could start one at
//   that moment, the process has that other thread already, and the answer is "more threads".  A
//   handler of a signal can start a thread between the answer and the registration.  It does no
//   harm: the registration then only waits as it does in each process with more threads.
//
// Kernel floor
//   membarrier came in 4.3, and its expedited command and that registration came in 4.14.  The
//   call is a feature call of foundation/os/KernelFloor.h: an older kernel gives enosys, and a
//   seccomp filter can give eperm or enosys.  The caller then takes a fence on each side, or
//   it does without the light side.

#include <foundation/ByteSeal.h>
#include <foundation/core/Choice.h>
#include <foundation/core/RecallGate.h>
#include <foundation/os/Errno.h>

#include <utility>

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
    // registered, so the kernel itself refuses no call.  A filter of the system calls that came
    // after the registration can refuse it, and then no barrier ran.  The caller that can go on
    // with no barrier takes try_run, and a refusal of run ends the process.
    // Complexity: one system call, and one interrupt of each CPU that runs a thread of the
    // process.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, Errno> try_run() const noexcept;
    void run() const noexcept;

    // Takes one closed gate or some of them, runs one barrier, and gives the gates back behind
    // it.  A refused barrier settles no gate: the closed ones stay with the caller and open at
    // their end.  Complexity: as run.
    template <class... Gates>
        requires(sizeof...(Gates) > 0)
    [[nodiscard]] ::foundation::core::settled_gates_t<Gates...>
    settle(::foundation::core::ClosedGate<Gates>&&... closed) const noexcept {
        run();
        return ::foundation::core::GateBarrierDoor::settle_(std::move(closed)...);
    }
    template <class... Gates>
        requires(sizeof...(Gates) > 0)
    [[nodiscard]] ::foundation::core::Result<::foundation::core::settled_gates_t<Gates...>, Errno>
    try_settle(::foundation::core::ClosedGate<Gates>&&... closed) const noexcept {
        CRUCIBLE_TRY(ran, try_run());
        static_cast<void>(ran);
        return ::foundation::core::GateBarrierDoor::settle_(std::move(closed)...);
    }

private:
    constexpr ProcessBarrier() noexcept {}

    friend class detail::ProcessBarrierDoor;

    // A copy of bytes builds no proof (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Registers the process one time, and gives the proof of the barrier, or the Errno of a kernel
// that refuses the registration (the kernel floor).
[[nodiscard]] ::foundation::core::Result<ProcessBarrier, Errno> register_process_barrier() noexcept;

// Registers the process when it has one thread, so the kernel waits for nothing.  A process with
// more threads, or with a count that the kernel does not tell, stays as it is (the process with
// one thread).  Complexity: one load after a registration, and else one or two system calls, and
// one more where a filter refuses the question.
void register_process_barrier_of_one_thread() noexcept;

// True when the process registered, also before its fork.  Complexity: one load.
[[nodiscard]] bool has_process_barrier() noexcept;

// The proof of the barrier when the process registered, or none.  It registers nothing.
// Complexity: one load.
[[nodiscard]] ::foundation::core::Option<ProcessBarrier> find_process_barrier() noexcept;

// True when the process registered, or when the kernel names the barrier and its registration
// among its commands (the registration on another thread).  It registers nothing and waits for
// nothing.  Complexity: one load, and before a registration one system call.
[[nodiscard]] bool can_register_process_barrier() noexcept;

}  // namespace foundation::os
