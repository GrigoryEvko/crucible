#pragma once

// The ids of a process and of a thread in the first pid namespace of the
// kernel, which the kernel calls the global ids.
//
// A process in a container has its own pid namespace.  getpid and gettid give
// its ids in that namespace, and the types of those ids are ProcessId and
// ThreadId of fixy/os/Process.h.  A BPF program and a record of a tracepoint
// hold the global ids.  The two differ in a container, and an id of one kind
// can name a different task as an id of the other kind.  So the two kinds have
// different types, and no function changes one into the other.
//
// The kernel gives its global ids to a process only through a BPF program
// (crucible/perf/detail/GlobalTask.h).

#include <cstdint>

namespace crucible::perf {

// The global id of a process: the id of its thread group.
enum class GlobalProcessId : std::uint32_t {
};

// The global id of a thread.
enum class GlobalThreadId : std::uint32_t {
};

}  // namespace crucible::perf
