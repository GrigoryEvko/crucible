// The compile-time checks of fixy/os/Process.h.

#include <fixy/os/Process.h>

#include <cstdint>
#include <type_traits>

namespace fixy::process::detail::process_invariants {

// The key of ptrace is an empty class, so each holder of the key keeps the
// size of its other members: a stop is its words, and a run is its state.
// The two clock keys hold two seals, and each seal of a class needs its own
// byte.  So a Child is its id and its descriptor, and a TracedChild adds one
// word for the clock keys after the seal of its key of ptrace.
static_assert(std::is_empty_v<PtraceKey>);
static_assert(sizeof(::fixy::time::ClockWaitKeys) == 2);
static_assert(sizeof(Child) == 2 * sizeof(std::int32_t));
static_assert(sizeof(TracedChild) == 3 * sizeof(std::int32_t));
static_assert(sizeof(SyscallStop) == 72);
// A stop holds the entry or the exit of its call, and only the arm of its
// match reads either one.
static_assert(!std::is_default_constructible_v<SyscallEntry> && !std::is_default_constructible_v<SyscallExit>);
static_assert(!std::is_constructible_v<SyscallExit, std::int64_t>);
static_assert(sizeof(TraceRun) == 32);

// A Child and a TracedChild come only from their spawn door or from a move, so
// each one holds the keys of a mint.  A stop and a run have no default either.
static_assert(!std::is_default_constructible_v<Child>);
static_assert(!std::is_default_constructible_v<TracedChild>);
static_assert(!std::is_default_constructible_v<SyscallStop>);
static_assert(!std::is_default_constructible_v<TraceRun>);

}  // namespace fixy::process::detail::process_invariants
