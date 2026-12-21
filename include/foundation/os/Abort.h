#pragma once

// The abort door of the base: the one call that ends the process with the
// signal SIGABRT.
//
// abort_process does the steps of abort of the C library through the signal
// door of foundation/os/SignalDoor.h, with the key that AbortSignalDoor makes
// in src/foundation/os/Abort.cpp:
//   1. It unblocks SIGABRT in the calling thread and sends it to that thread.
//      A handler of SIGABRT runs first, on the thread of the call: the report
//      of the fatal handlers of fixy/os/Signal.h, or a handler of a test that
//      does not return, such as the abort probe of the tests.
//   2. When a handler returns, or the process ignores SIGABRT, the door puts
//      back the default action, unblocks the signal again and sends it again.
//      The default action ends the process with SIGABRT, and the kernel writes
//      its core dump where the core limit and the dumpable flag let it.  So a
//      parent reads the end by the signal 6 and the core flag of the kernel.
//   3. When the process still runs, a trap instruction ends it, and
//      exit_group(127) ends it after a trap that returns.
// No exit hook runs, and no stream of the C library is flushed, as abort of
// the C library flushes none since glibc 2.27.  The masks of the other threads
// do not change.  The door allocates nothing and takes no lock, so it is safe
// in a signal handler.
//
// Rule R20 of misc/01_10_2026_quarantine.md names this door as the one door
// that may reset the disposition of SIGABRT, in the step 2.
//
// The lock of the C library.  abort of glibc 2.36 and later holds a lock from
// its reset of the default action to its second send, against a sigaction of
// another thread.  The door cannot take that lock.  A thread that installs a
// handler of SIGABRT through the C library in that moment can run its handler
// one time.  The trap and exit_group(127) still end the process.
//
// ThreadSanitizer intercepts abort only to flush the streams of the C library,
// which the base does not write.  The steps of the door take the routes of the
// signal door in a build with ThreadSanitizer, so the sanitizer sees each
// signal.
//
// The door file src/foundation/os/Abort.cpp includes no system header and
// calls no function of the C library, so no library of the base imports
// abort.  Each path of the base that ends the process ends here: the contract
// handler, the fatal exit of the Report family, the failure arm of the
// assertion macros and the cold aborts of foundation.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <cstdint>

namespace foundation::os {

// The number of the signal SIGABRT, which abort_process sends.  The number is
// the same on x86_64 and aarch64.  src/fixy/os/Signal.cpp checks it against
// the signal abort of foundation/os/SignalWords.h, and test_os_signal_door
// checks that one against <signal.h>.
inline constexpr std::uint8_t kAbortSignal = 6;

// Ends the process with SIGABRT.  The function does not return.
[[noreturn, gnu::cold]] void abort_process() noexcept;

}  // namespace foundation::os
