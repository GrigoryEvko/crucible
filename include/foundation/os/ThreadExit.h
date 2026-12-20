#pragma once

// The end of a thread: the door that runs a hook of the base when the calling
// thread ends (owner decision OD5 of the allocator design).
//
//   ThreadExitHook              a function of the base with no argument that
//                               does not throw
//   run_at_thread_exit(hook)    runs hook when the calling thread ends, or
//                               gives the error of the C library
//   ThreadExitRecord            a function of the base and the erased address
//                               of the object that it takes
//   run_at_thread_exit(record)  calls the function of record with its address
//                               when the calling thread ends
//
// Record
//   A hook with an object, such as the hook that writes the end word of a
//   thread of fixy/os/ThreadTasks.h, keeps the object in a record that its
//   owner holds, and not in a cell of thread storage, where a borrow would
//   outlive its frame.  The owner keeps the record alive until the call
//   begins.  The door gives the C library the address of the record, and the
//   trampoline reads the function and the address before the call, so the
//   call can end the record and its object, and no code reads the record
//   after the call begins.  The C library keeps its own node of each
//   registration, so it reads no byte of the record either.
//
// Who uses it
//   A thread of the thread door of fixy ends its own state in the door, after
//   its body.  A foreign thread, such as a thread of Python or of a library,
//   runs no code of the base at its end.  So an owner of state of each thread
//   registers its hook here at the first use of a thread: the heap of the
//   thread (foundation/alloc/Root.h) and the thread slot of the pool.  One
//   door serves each such owner, and each owner registers its hook one time
//   for each thread and keeps that fact itself.
//
// Order
//   The C library runs the hooks of a thread in the reverse order of their
//   registration, at the end of the thread, after its start function
//   returns or after pthread_exit, and before the destructors of the thread
//   storage of C++.  For the main thread, the hooks run at exit().  A thread
//   that ends through a fatal end of the process runs no hook.
//
// Call
//   The door registers through __cxa_thread_atexit_impl of glibc, which
//   libstdc++ calls for each thread_local destructor.  The base holds no
//   symbol of libstdc++, so the door calls the C library directly, in one
//   member of the archive (one row of the ledger of the symbols of the
//   archive).  The registration allocates one record in the C library, so a
//   refusal gives enomem.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  The door file
// is src/foundation/os/ThreadExit.cpp.

#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>

namespace foundation::os {

// A hook of the end of a thread.
using ThreadExitHook = void (*)() noexcept;

// A hook of the end of a thread with the object that it takes (the record).
// The owner of the record keeps the record and its object alive from the
// registration until the call begins.  The call itself can end both, as the
// end word of a thread of the thread door does when its joiner frees the
// task, because the door reads no field of the record after the call begins.
struct ThreadExitRecord {
    void (*call)(core::ErasedAddress argument) noexcept = nullptr;
    core::ErasedAddress argument{};
};

// Runs hook when the calling thread ends (the order).  The hook runs on the
// ending thread.  Complexity: one call of the C library, which allocates one
// record.
[[nodiscard]] core::Result<core::Unit, Errno> run_at_thread_exit(ThreadExitHook hook) noexcept;

// Calls the function of record with its address when the calling thread ends
// (the order, the record).  The call runs on the ending thread.  Complexity:
// one call of the C library, which allocates one record.
[[nodiscard]] core::Result<core::Unit, Errno> run_at_thread_exit(ThreadExitRecord const& record) noexcept;

}  // namespace foundation::os
