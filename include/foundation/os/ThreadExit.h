#pragma once

// The end of a thread: the door that runs a hook of the base when the calling
// thread ends (owner decision OD5 of the allocator design).
//
//   ThreadExitHook              a function of the base with no argument that
//                               does not throw
//   run_at_thread_exit(hook)    runs hook when the calling thread ends, or
//                               gives the error of the C library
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

#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>

namespace foundation::os {

// A hook of the end of a thread.
using ThreadExitHook = void (*)() noexcept;

// Runs hook when the calling thread ends (the order).  The hook runs on the
// ending thread.  Complexity: one call of the C library, which allocates one
// record.
[[nodiscard]] core::Result<core::Unit, Errno> run_at_thread_exit(ThreadExitHook hook) noexcept;

}  // namespace foundation::os
