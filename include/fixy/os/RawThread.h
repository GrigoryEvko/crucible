#pragma once

// The raw start and the raw join of a thread of the C library.  The source
// src/fixy/os/RawThread.cpp is the one owner of <pthread.h>, and it makes these
// uses of it:
//
//   with_start_attributes(key, options, policy, call)
//                    makes the attributes of the threads of one call, gives
//                    them to call, and ends them
//   place_task(attributes, options, position)
//                    gives the next thread the CPU of its task
//   start_thread(attributes, handle, routine, argument)
//                    starts one thread
//   try_join_thread(key, handle)
//                    one try of the join, which never blocks
//   join_thread(key, handle)
//                    the join, which sleeps until the thread ended
//   end_joins()      tells that a call joined its last thread
//   turn_cancellation_off()
//                    refuses each cancel of the calling thread from now on
//   gives_signal_stack()
//                    false: the C library gives a thread no alternate signal
//                    stack, so the thread door maps one
//   has_started_thread()
//                    true after the first start of a thread.  It takes no
//                    key, because it starts nothing
//
// Attributes
//   The attributes hold a type of <pthread.h>, whose size is not the same on
//   each platform.  So the class has its definition in the source, and an
//   object of it stands only in the frame of with_start_attributes.
//
// Caller
//   Each call takes a RawThreadKey, or the attributes that a call with the key
//   gave.  Only the thread door of
//   fixy/os/ThreadTasks.h, the test door of fixy/os/ThreadBlock.h and the turn of
//   the memory helper make one.
//   A thread of this door has no gate, no name, no alternate signal stack and
//   no duty for its heap.  Each of them comes from the thread door, so each
//   other caller starts its threads there.
//
// Memory helper
//   A take of the allocator starts the memory helper (fixy/os/MemoryHelper.h).
//   The take can run in a constructor of a library, under the lock of the
//   loader.  A hook of the end of a thread can take a block of malloc on the
//   new thread, and an alternate signal stack is one more map that the kernel can
//   refuse.  So the helper has neither, and nothing on it fails.  It waits for its
//   starter only until that thread gives the turn, which needs neither of the
//   two locks.  It has a loop of a fixed depth with no recursion, and it takes no
//   block.  An overflow of its stack meets the guard page and ends the process
//   with no report.
//
// Code
//   A call of <pthread.h> gives its error number as its result, and zero for a
//   success.  foundation::os::error_of_code gives the Errno of such a code.

#include <fixy/os/ThreadTasks.h>
#include <foundation/ByteSeal.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Id.h>

#include <cstdint>

namespace fixy::thread {

namespace detail {

// The door of the thread door to the key below (src/fixy/os/ThreadTasks.cpp).
class ThreadDoorKey;

}  // namespace detail

// The door of a test to the key below (fixy/os/ThreadBlock.h).
class ThreadBlockDoor;

// The key of the raw calls (the caller).  Its constructor is private, and each
// friend is a door class with one definition.
class [[nodiscard]] RawThreadKey final {
    friend class detail::ThreadDoorKey;
    friend class ThreadBlockDoor;
    friend class ::foundation::alloc::MemoryHelperTurn;

    constexpr RawThreadKey() noexcept = default;

    // A copy of bytes builds no key (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

}  // namespace fixy::thread

namespace fixy::thread::detail {

struct TaskPositionTag final {};

// The position of a task in the list of one call, from 0.
using TaskPosition = ::foundation::core::Id<TaskPositionTag, std::uint64_t>;

// The attributes of each thread of one call (the attributes).
class StartAttributes;

// The starts of one call, with their type removed.  The result is a code of the
// C library.
using AttributesCall = ::foundation::core::CallRef<int(StartAttributes&) noexcept>;

// Makes the attributes of the options and of the policy, and calls call with
// them.  The code is the one of the call that refused an option, and call then
// does not run, or else the one that call gives.  The attributes end in each
// case.
[[nodiscard]] int with_start_attributes(RawThreadKey key, ThreadOptions const& options, StartPolicy policy,
                                        AttributesCall const& call) noexcept;

// Gives the next thread of the call the CPU of its task under OneCpuEach, and
// gives the code of the C library.  The attributes keep the mask of the options
// under SharedMask, and for an empty mask.
[[nodiscard]] int place_task(StartAttributes& attributes, ThreadOptions const& options, TaskPosition position) noexcept;

// True after a call of start_thread started a thread in the process, or in a
// parent of the process before its fork.  The functions of the C library are
// faster before the first thread of a process: a read of one byte takes 0.40 us
// and not 0.57 us, on an EPYC 9754 with Linux 7.2.  The first start has this
// price for the life of the process, and for each child of a later fork.  So
// after an answer of true, one more thread does not have this price.  An answer
// of false tells nothing of a thread that other code started.  One load.
[[nodiscard]] bool has_started_thread() noexcept;

// Starts one thread that runs routine(argument), writes its handle, and gives
// the code of the C library.  A refused start leaves the handle as it was.
[[nodiscard]] int start_thread(StartAttributes const& attributes, std::uint64_t& handle, void* (*routine)(void*),
                               void* argument) noexcept;

// One try of the join of a thread, which never blocks.  The code is 0 after the
// kernel cleared the thread id of the thread, and the C library frees the
// thread then.  EBUSY tells that the thread still runs.
[[nodiscard]] int try_join_thread(RawThreadKey key, std::uint64_t handle) noexcept;

// The join of a thread.  The calling thread sleeps in the kernel until the
// kernel cleared the thread id of the thread, and the C library frees the thread
// then.  The sleep has no limit, and it is no cancellation point.  The code is 0,
// or the error of a handle that names no thread to join.
[[nodiscard]] int join_thread(RawThreadKey key, std::uint64_t handle) noexcept;

// Tells that the calling thread joined the last thread of a call.  The C library gives the memory
// of a thread back in its join, so this door does nothing.  A start that keeps the stacks of
// ended threads gives back what it does not keep here, for all threads of the call at one time.
// The memory helper joins with no such call: its one thread leaves at most one stack, and the
// next call takes it.
void end_joins() noexcept;

// True when start_thread gives each thread an alternate signal stack of its own.  With an answer
// of false, the thread door maps one for each thread (the alternate stack of fixy/os/ThreadTasks.h).
[[nodiscard]] bool gives_signal_stack() noexcept;

// Turns the cancellation of the calling thread off, as the last act of a thread of
// the thread door.  A cancel that waits, or that comes later, then does not act in
// the destructors of the thread keys (the end of a thread of
// fixy/os/ThreadTasks.h).
void turn_cancellation_off() noexcept;

}  // namespace fixy::thread::detail
