#pragma once

// The end of a thread: the door that runs the hooks of the base when the
// calling thread ends (the row D12 of misc/01_10_2026_quarantine.md).
//
// Each thread has a heap of its own, and its cleanup must run when the thread
// ends.  For a thread that the base did not start, only the C library can tell
// the base of that end.
//
//   ThreadExitPlace                  the owners of a hook, in the order of the
//                                    runs of their hooks
//   ThreadExitHook                   a function of the base with no argument that
//                                    does not throw
//   run_at_thread_exit(place, hook)  runs hook when the calling thread ends, or
//                                    gives the error of the C library
//   run_last_at_thread_exit(record)  calls record, an ErasedCall of
//                                    foundation/core/CallRef.h, when the calling
//                                    thread ends, after each hook
//   end_thread_now(record)           the same for a thread whose registration
//                                    was refused, as its last act
//
// Who uses it
//   A thread of the thread door of fixy ends its own state in the door, after
//   its body.  A foreign thread, such as a thread of Python or of a library,
//   runs no code of the base at its end.  So an owner of state of each thread
//   registers its hook here at the first use of a thread: the heap of the
//   thread (foundation/alloc/Root.h), the thread slot (foundation/ThreadSlot.h)
//   and the session watch (fixy/session/Watch.h).
//
// Key
//   The door has one thread key of the C library for the process.  The start
//   step thread_exit_key of foundation/StartOrder.h makes it, before main or
//   while dlopen loads the library.  The C library holds the values of the first
//   32 keys inside the record of each thread, so a registration takes no memory
//   there, also at the most mappings of the process or at the limit of its
//   address space.  A key above them takes 512 bytes from the C library at the
//   first registration of a thread, and a refusal of them gives enomem.  With no
//   free key, the step leaves the door with none, and each later registration
//   asks for one.  Until it gets one, a registration gives eagain.
//   The other door of the C library, the registration of a destructor of
//   thread storage, ends the process when it gets no memory.  So the base does
//   not call it.
//   Two threads that ask for the missing key at one time can each get one.  The
//   first one is the key of the door, and the other one stays with no use.
//
// Places
//   Each owner has a place, and the thread storage holds one bit for each
//   place.  A registration writes the hook of the place into the table of the
//   process and sets the bit.  So a second registration of a place before the
//   end of the thread adds no run.  The table and the bits are process-wide
//   (CRUCIBLE_PROCESS_WIDE), and they are constant at the load of the library.
//   So a registration is correct in each start step, and with two shared
//   libraries that hold the base.  Each library that holds the base stays loaded
//   (nodelete), so the hook of a place stays in the process.
//
// Order
//   The hooks run in the order of the places, and the record runs after each of
//   them.  They run on the ending thread, after its start function returned or
//   after pthread_exit, and after the destructors of its thread storage of C++.
//   A destructor of thread storage thus still finds the heap and the slot of
//   its thread.  The hooks run beside the destructors of the other thread keys,
//   in the order of the keys.
//   The heap has the last place, because the hook of a different owner can give
//   memory back.
//   The main thread runs its hooks at pthread_exit.  It runs none at exit(),
//   which ends the process with each thread of it.  A thread that ends through a
//   fatal end of the process runs no hook.
//
// Uses after the hooks
//   A destructor of another key can use an owner of the base again after the
//   hooks ran.  The owner then registers again, and the C library runs the
//   destructor of the key of the door one more time.  It goes through the keys at
//   most kThreadExitRounds times.  A use after the run of the last round stays: a
//   heap that a thread claims there is held for the life of the process, and so
//   is a thread slot.  No hook of the base registers a hook, so the hooks rest
//   after one round.
//
// Refusal
//   A refused registration keeps the bit of its place.  The next registration of
//   the thread that succeeds covers it, so the hook still runs.  When none
//   succeeds, the hook of a foreign thread does not run.  Each owner states what
//   that costs.
//
// Record
//   A hook with an object, such as the one that writes the end word of a thread
//   of fixy/os/ThreadTasks.h, is an ErasedCall that the owner of the object
//   holds, and not a cell of thread storage, where a borrow would outlive its
//   frame.  The owner keeps the record alive until the call begins.  The value of
//   the key holds the address of the record.  The trampoline reads the two words
//   of the record before the call, so the call can end the record and its object,
//   as the end word of a thread does when its joiner frees the task.  No code
//   reads the record after the call begins.  A thread holds at most one record.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  The door file
// is src/foundation/os/ThreadExit.cpp.

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

// A hook of the end of a thread.
using ThreadExitHook = void (*)() noexcept;

// The owners of a hook, in the order of the runs of their hooks (the places).
enum class ThreadExitPlace : std::uint8_t {
    // A test that reads the state of a thread before each hook of the base.
    first_probe,
    // fixy/session: the record of the thread in the watch, while the slot of the
    // thread still holds the generation of its token.
    session_watch,
    // A test that reads the state of a thread between the watch and the slot.
    second_probe,
    // foundation: the dense slot of the thread.
    thread_slot,
    // foundation/alloc: the heap of the thread.
    heap,
};

inline constexpr std::size_t kThreadExitPlaces = 5;

// The most times that the C library goes through the thread keys of an ending
// thread, which is PTHREAD_DESTRUCTOR_ITERATIONS of glibc.
inline constexpr std::uint32_t kThreadExitRounds = 4;

namespace detail {

// The state of the door for the process.
struct ThreadExitDoor {
    // The thread key of the door plus one, or zero for none.
    core::Atomic<std::uint32_t> key_word{std::uint32_t{0}};
    // The hook of each place, or null before its first registration.
    core::Atomic<ThreadExitHook> hooks[kThreadExitPlaces]{};
};

CRUCIBLE_PROCESS_WIDE inline constinit ThreadExitDoor thread_exit_door{};

// The registrations of the calling thread: the bit of each place whose hook has
// to run, and the two bits of the value of the key above them.
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local std::uint8_t thread_exit_bits = 0;

}  // namespace detail

// Runs hook when the calling thread ends, at the place of its owner (the order).
// The hook runs on the ending thread.  The error is enomem or eagain (the key),
// and the place then waits for the next registration that succeeds (the
// refusal).  Complexity: O(1).  The first registration of a thread calls the C
// library one time.
[[nodiscard]] core::Result<core::Unit, Errno> run_at_thread_exit(ThreadExitPlace place, ThreadExitHook hook) noexcept;

// Calls record when the calling thread ends, after each hook (the record).  The
// call runs on the ending thread.  The owner of the record keeps the record and
// its object alive from the registration until the call begins.  A second record
// of a thread gives ebusy, and the other errors are the ones of
// run_at_thread_exit.  Complexity: one call of the C library.
[[nodiscard]] core::Result<core::Unit, Errno> run_last_at_thread_exit(core::ErasedCall const& record) noexcept;

// Ends the calling thread for the base as its last act, after a refused
// run_last_at_thread_exit.  It registers the record again.  When that is refused
// too, it runs each hook that waits and then calls the record.  So the record is
// the last one in each case.  Complexity: one call of the C library, and the
// hooks.
void end_thread_now(core::ErasedCall const& record) noexcept;

}  // namespace foundation::os
