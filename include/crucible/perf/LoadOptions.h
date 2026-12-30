#pragma once

// The options of a load of a facade of the perf layer: the lines that the
// load reports on stderr, the programs that count the system calls, and the
// sample periods of the PMU events.  The entry of a program gives them, such
// as the vessel from the environment of Python, and a test or a bench in its
// code.  The perf layer reads no environment.  A load that takes the default
// options reports each facade that does not come up, counts the system calls
// with tracepoints, and samples each PMU event at the period of the event.

#include <fixy/Core.h>
#include <foundation/core/NonZeroCount.h>

#include <cstdint>

namespace crucible::perf {

// The lines that a load reports on stderr.
enum class LoadReports : std::uint8_t {
    // No line.
    none = 0,
    // The lines of each facade that does not come up, and a line for each
    // facade whose programs attach only in part.
    failures = 1,
    // The lines of failures, a line for each program that does not attach,
    // and the log of the verifier for a program that it refuses.
    each_step = 2,
};

// The sample periods of the PMU events of the facade PmuSample.  A period is
// the count of the events between two samples.  No value takes the period of
// the event (fixy/os/PerfEvent.h and src/perf/PmuSample.cpp).
struct PmuPeriods {
    // The cache, branch and TLB events.
    ::fixy::Option<::foundation::core::NonZeroCount> hardware{};
    // The two events of the dynamic AMD PMU.
    ::fixy::Option<::foundation::core::NonZeroCount> dynamic{};
    // The software events.
    ::fixy::Option<::foundation::core::NonZeroCount> software{};
};

// The programs with which the sense hub counts the system calls of the process.  Each
// form fills the same counters.  A load asks for one form.  When the kernel does not have
// it, refuses it or gains nothing from it, the load takes the next form before it in this
// list, down to the tracepoints, which each kernel has.
//
// Linux 7.2 runs the programs of the first two forms with preemption on.  A thread that
// loses its CPU inside of one hides the calls of each other thread on that CPU until it
// runs again.  The kernel counts the hidden runs, so a window of the hub gives an interval
// that holds the true count.
//
// Calls in progress of a load
//   The traced and the probed functions count a call at its exit only when they came before
//   its enter.  A call that a thread is in at the load, such as the wait of a parked thread
//   pool, ends later with no count.  So the load looks one time at each thread of the
//   process, and each window of the hub gets one more at its upper end for each such call,
//   in the group of the call.  A thread that runs all the time of the look, and one that the
//   kernel does not tell, count in each group of the system calls.  The number stays for the
//   life of the hub, because no window can tell whether the call already ended.  It is a
//   part of the range and no error: a group with no such call stays exact.  The tracepoints
//   count these calls too.
enum class SystemCallForm : std::uint8_t {
    // One tracepoint program for each call.  The end of each one waits for the kernel, one
    // after the other.  Each system call of the host pays about 50 ns while a hub is open,
    // also a call that no program counts.
    tracepoints = 1,
    // One program for each group of calls, which the kernel calls from the functions of the
    // calls.  Linux 7.2.10 has this attach.  A call that no program counts pays nothing.
    // The kernel patches its code for each program at the start, and it waits for fewer
    // programs at the end.  On a host of 224 CPUs, the hub starts about 130 ms later than
    // with the tracepoints, 370 ms in place of 240, and it ends about 1.5 s sooner, 1.2 s in
    // place of 2.8.  So a load takes this form only when its caller names it, and a start
    // on a thread takes it by default (crucible/perf/SenseHubStart.h).
    traced_functions,
    // One program at the entry of the counted calls and one at their exit, which run
    // with preemption off.  So each call counts, also when threads share a CPU.  The
    // caller asks for this form by name, because the whole host pays two prices for it:
    //   1. A counted call costs 160 ns more than with tracepoints on an idle host, and
    //      230 to 450 ns more on a host of 224 busy CPUs, in each process.
    //   2. From the first attach, the kernel keeps a stack of 4 KB for each thread of the
    //      host, about 90 MB for 22,000 threads.  It keeps them after the hub ends.
    // A kernel that runs its tracepoint programs with preemption off gains nothing from
    // this form.
    probed_functions,
};

// The options of one load.
struct LoadOptions {
    LoadReports reports = LoadReports::failures;
    // The form of the sense hub alone.
    SystemCallForm system_calls = SystemCallForm::tracepoints;
    std::uint16_t pad_before_wide = 0;
    std::uint32_t pad_before_periods = 0;
    PmuPeriods pmu_periods{};
};

// The options of a load that reports no line, such as the load of a test
// that runs on a host with no CAP_BPF.
inline constexpr LoadOptions kQuietLoad{.reports = LoadReports::none};

}  // namespace crucible::perf
