#pragma once

// The argument words of the prctl calls of the doors: the dumpable flag of
// the child door (foundation/os/ChildProcess.h), the setting of the
// transparent huge pages of the page door (fixy/os/Pages.h), the name and the
// timer slack of a thread of the thread door (fixy/os/ThreadTasks.h), the read
// of the timestamp counter of the trap door (fixy/os/CounterTrap.h), and the
// read of the auxiliary vector (foundation/os/Auxiliary.h).
//
// The options are the values of <linux/prctl.h> on x86_64 and aarch64.  The
// door file src/foundation/os/Syscall.cpp compares each one with that header,
// so the doors include no header of the kernel.
//
// This header is in the floor layer F0_os of utils/rule-table.txt.

namespace foundation::os {

// The option of prctl that sets the dumpable flag of the process
// (PR_SET_DUMPABLE).
inline constexpr int kPrctlSetDumpable = 4;

// The values of the dumpable flag: no core dump and no read of the memory by
// a tracer, and the default flag.  The kernel names them SUID_DUMP_DISABLE and
// SUID_DUMP_USER, and <linux/prctl.h> gives no name for them, so the door
// file has no word to compare.  prctl(2) states the two values.  The test of
// the child door reads the flag in a child, and a traced child reads its
// memory only when it is dumpable, so a wrong value fails the test.
inline constexpr int kNotDumpable = 0;
inline constexpr int kDumpable = 1;

// The options of prctl that set and read the refusal of transparent huge
// pages for the process (PR_SET_THP_DISABLE and PR_GET_THP_DISABLE).
inline constexpr int kPrctlSetThpDisable = 41;
inline constexpr int kPrctlGetThpDisable = 42;

// The option of prctl that sets the name of the calling thread (PR_SET_NAME).
// The kernel copies at most 15 characters and a zero, as the comm of the
// thread.
inline constexpr int kPrctlSetName = 15;

// The option of prctl that sets the timer slack of the calling thread in
// nanoseconds (PR_SET_TIMERSLACK).  A slack of zero gives the thread the slack
// that it had at its start, so one nanosecond is the least one.
inline constexpr int kPrctlSetTimerSlack = 29;
inline constexpr unsigned long kLeastTimerSlackNanos = 1;

// The options of prctl that read and set what a read of the timestamp counter
// does (PR_GET_TSC and PR_SET_TSC), and its two states: the read gives the
// count (PR_TSC_ENABLE), or it sends SIGSEGV (PR_TSC_SIGSEGV).
inline constexpr int kPrctlGetCounterRead = 25;
inline constexpr int kPrctlSetCounterRead = 26;
inline constexpr int kCounterGivesCount = 1;
inline constexpr int kCounterSendsSignal = 2;

// The option of prctl that copies the auxiliary vector of the calling process
// (PR_GET_AUXV).  The answer is the size of the whole vector in bytes, and the
// kernel writes at most the size of the buffer.  The third argument is that
// size, and the fourth and the fifth are zero.  The kernel gives the vector to a
// process that is not dumpable too.
inline constexpr int kPrctlGetAuxiliaryVector = 0x41555856;

}  // namespace foundation::os
