#pragma once

// The values that a count of a sense can truly have.
//
// The kernel skips the run of a BPF program that is busy on its CPU, and it counts the
// skipped runs.  So a sense that asks for them knows the most events that its count can lack.
//
// Wide ranges
//   A program is busy when a thread lost its CPU inside of it, and the next thread on that
//   CPU then loses its own event.  So a range is wide when more threads than CPUs run, or when
//   some threads share a CPU by their affinity.  The programs can then miss most of the events.
//   A reader of such a range can do this:
//   - Give each thread of the measured work a CPU of its own.  The kernel then skips few runs
//     or none.
//   - Load the sense directly before the work, because a range holds each loss since the load.
//   - Read the counter of the sense hub in the form probed_functions, for an event that the hub
//     counts too, such as a futex wait.  The programs of that form lose no event to a thread
//     that shares its CPU.  SystemCallForm of crucible/perf/LoadOptions.h gives the price of
//     that form for the host.

#include <fixy/atoms/Syscall.h>
#include <fixy/os/GrantKey.h>

#include <cstdint>

namespace crucible::perf {

// The end of a range with no upper end, and the skipped runs that nobody can count.
inline constexpr uint64_t kNoBound = ~uint64_t{0};

// The values that a counter can truly have.  The true value lies from low to high, and it
// is low when both ends are equal.  A high of kNoBound says that no upper end is known.
struct CountRange final {
    uint64_t low = 0;
    uint64_t high = kNoBound;

    [[nodiscard]] constexpr bool is_exact() const noexcept { return low == high; }
    [[nodiscard]] constexpr bool operator==(CountRange const&) const noexcept = default;
};

// The key of the bpf system calls that read the skipped runs, one call for each program.
using SkippedRunsKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::bpf>;

template <class Ctx>
concept CtxMayReadSkippedRuns = ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::bpf, Ctx>;

}  // namespace crucible::perf
