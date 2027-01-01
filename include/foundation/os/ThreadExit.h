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
//   has_thread_exit_key()            true when the door has its thread key
//   run_at_thread_exit(place, hook)  runs hook when the calling thread ends, or
//                                    gives the error of the C library
//   has_hook_at_thread_exit(place)   true when the hook of that place runs at the
//                                    end of the calling thread
//   run_last_at_thread_exit(record)  calls record, an ErasedCall of
//                                    foundation/core/CallRef.h, when the calling
//                                    thread ends, after each hook
//   run_refused_hooks_now()          runs the hooks that the C library refused,
//                                    as the last act of a thread
//   run_hooks_between_bodies()       runs each hook that waits, and the thread
//                                    goes on
//
// Who uses it
//   A foreign thread, such as a thread of Python or of a library, runs no code
//   of the base at its end.  So an owner of state of each thread
//   registers its hook here at the first use of a thread: the heap of the
//   thread (foundation/alloc/Root.h), the thread slot (foundation/ThreadSlot.h)
//   and the session watch (fixy/session/Watch.h).  The memory helper
//   (fixy/os/MemoryHelper.h) registers one on the first thread of the process,
//   before main and in each child of a fork.
//
// Key
//   The door has one thread key of the C library for the process.  The start
//   step thread_exit_key of foundation/StartOrder.h makes it, before main or
//   while dlopen loads the library.  The C library holds the values of the first
//   32 keys inside the record of each thread, so a registration takes no memory
//   there, also at the most mappings of the process or at the limit of its
//   address space.  A key above them takes 512 bytes from the C library at the
//   first registration of a thread, and a refusal of them gives enomem.
//   Two threads that ask for a missing key at one time can each get one.  The
//   first one is the key of the door, and the other one stays with no use.
//
// Process with no free key
//   The C library has 1,024 keys.  When other code took each of them, the start
//   step leaves the door with none, and each thread asks for one at its
//   registration.  While there is none, the registration goes through the other
//   door of the C library, __cxa_thread_atexit_impl, which keeps a destructor of
//   thread storage.  That door ends the process when it gets no memory, so it
//   serves only here.  Its hooks run beside the destructors of the C++ thread
//   storage of the thread, the last registration first.  So the destructor of an
//   object that is older than the registration claims its owner again, and so does
//   the destructor of a thread key.  The C library runs no hook for a claim in a
//   key, and that heap and that slot stay held.
//   A thread that registered so, and then registers a record after a key became
//   free, has one call from each door.  Each call reads from its value whether it
//   has the record, so each hook and the record run one time.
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
//   The main thread runs its hooks at pthread_exit, before the destructors of its
//   thread storage, which the C library runs only at the end of the process.  It
//   runs none at exit(), which ends the process with each thread of it.  With no
//   free key, it is the reverse: its hooks run at exit() and not at pthread_exit.
//   A thread that ends through a fatal end of the process runs no hook.
//
// Late cancel
//   A cancel that acts on a thread in the destructor of a thread key, after its
//   start function returned, ends the walk of the C library through the keys.  No
//   later destructor runs.  A foreign thread then keeps its heap and its slot for
//   the life of the process, and no process ends for it.  A thread of the thread
//   door of fixy turns its cancellation off as its last act, so it runs each hook.
//   A cancel in the body, and pthread_exit, run each hook too, and the one of the
//   heap then gives the heap of a thread of the thread door back (the life of a heap
//   of foundation/alloc/Root.h).
//   A cancel of the asynchronous type, and a handler of a signal that calls
//   pthread_exit, can cut a hook in its middle.  POSIX permits neither use here.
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
// Thread with more than one body
//   A parked thread of fixy/os/ParkedThreads.h runs the bodies of some calls, one after
//   the other.  Each body starts with the state of a new thread.  So the thread runs its
//   hooks after each body, in their order, and each owner of the base gives its state
//   back as at the end of a thread.  The registration with the C library stays, so the
//   next body that registers a hook asks for nothing.  The record does not run then.
//
// Refusal
//   A refused registration keeps the bit of its place.  The next registration of
//   the thread that succeeds covers it, so the hook still runs.  When none
//   succeeds, a thread of the thread door whose body returns runs its hooks as its
//   last act (run_refused_hooks_now).  The hook of a foreign thread does not run,
//   and neither does the one of a body that ends its thread itself.  Each owner
//   states what that costs.
//
// Record
//   A hook with an object is an ErasedCall that the owner of the object
//   holds, and not a cell of thread storage, where a borrow would outlive its
//   frame.  The owner keeps the record alive until the call begins.  The value of
//   the registration is the address of the record.  The trampoline reads the two
//   words of the record before the call, so the call can end the record and its
//   object, as an owner does that frees both at the word of the call.  No code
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
    // fixy/os: the end of the memory helper, on the first thread of the process.
    memory_helper,
    // foundation: the dense slot of the thread.
    thread_slot,
    // foundation/alloc: the heap of the thread.
    heap,
};

inline constexpr std::size_t kThreadExitPlaces = 6;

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
// to run, and above them a bit for each value that the C library holds.
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local std::uint8_t thread_exit_bits = 0;

}  // namespace detail

// True when the door has a thread key of the C library.  With none, the hooks of the main thread run at exit()
// and not at pthread_exit (the order).
[[nodiscard]] inline bool has_thread_exit_key() noexcept {
    return detail::thread_exit_door.key_word.load_acquire() != 0;
}

// Runs hook when the calling thread ends, at the place of its owner (the order).
// The hook runs on the ending thread.  The error is enomem (the key), and the
// place then waits for the next registration that succeeds (the refusal).
// Complexity: O(1), and one call of the C library at the first registration of a
// thread.  In a process with no free key, that call is linear in the keys.
[[nodiscard]] core::Result<core::Unit, Errno> run_at_thread_exit(ThreadExitPlace place, ThreadExitHook hook) noexcept;

// True when the hook of that place runs at the end of the calling thread.  A child of a fork has the
// registrations of the thread that forked.  Complexity: one load.
[[nodiscard]] bool has_hook_at_thread_exit(ThreadExitPlace place) noexcept;

// Calls record when the calling thread ends, after each hook (the record).  The
// call runs on the ending thread.  The owner of the record keeps the record and
// its object alive from the registration until the call begins.  A second record
// of a thread gives ebusy, and the other errors are the ones of
// run_at_thread_exit.  Complexity: one call of the C library.
[[nodiscard]] core::Result<core::Unit, Errno> run_last_at_thread_exit(core::ErasedCall const& record) noexcept;

// Runs each hook that waits when the C library refused each registration of the
// calling thread, and does nothing else.  It is the last act of a thread, and a
// thread of the thread door of fixy makes it.  Complexity: one load, and the hooks.
void run_refused_hooks_now() noexcept;

// Runs each hook that waits, in the order of the places, and the thread goes on (the
// thread with more than one body).  Complexity: one load, and the hooks.
void run_hooks_between_bodies() noexcept;

}  // namespace foundation::os
