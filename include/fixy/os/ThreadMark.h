#pragma once

// The mark of the kernel state of a thread, which each change of that state moves.
//
//   read_thread_mark()       the mark of the calling thread now
//   count_thread_change()    moves the mark, and each door that changes the state of its
//                            thread calls it
//
// State
//   The kernel keeps some state for each thread: its scheduling policy, its nice value,
//   its CPUs, its memory policy, its signal mask and its name.  A new thread takes
//   it from its starter.  A thread that runs the bodies of more than one call
//   (fixy/os/ParkedThreads.h) would show a body the state that an earlier body left.  So
//   it compares its mark after each body, and a moved mark ends it.
//
// Which doors move it
//   A change of the CPUs takes a new pin event (fixy/os/CpuPinned.h), and the mark holds
//   that event.  The other doors of the base count: the policy and the nice value of
//   fixy/os/Sched.h, the memory policy of fixy/os/NumaPlacement.h, the signal mask of
//   fixy/os/Signal.h and the name of fixy/os/ThreadName.h.  A scope that changes the state
//   and gives it back moves the mark too, because a thread that starts inside of the scope
//   keeps the state of the scope.  Two changes move no mark: the trap of the counter of
//   fixy/os/CounterTrap.h, which only a test sets, and a change that foreign code makes with
//   a call of its own.
//
// The compare costs two loads and no system call.  The count wraps after 2^32 changes.
//
// The count is an inline cell of this header, so a door that counts links no other object
// for it.  The cell takes 4 bytes of the static TLS of the process.  The read of a mark also
// needs the pin event, so it has a source of its own, src/fixy/os/ThreadMark.cpp.
//
// This header is in the layer X3_os of utils/rule-table.txt.

#include <foundation/Platform.h>

#include <cstdint>

namespace fixy::thread {

namespace detail {

// The count of the changes of the calling thread.  Only count_thread_change() writes it.
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local std::uint32_t tls_thread_changes = 0;

}  // namespace detail

// The mark of the kernel state of one thread (the state).  Two marks of one thread are
// equal when no door of the base changed its state between the two reads.
struct ThreadMark final {
    std::uint64_t pin_event = 0;
    std::uint64_t changes = 0;

    [[nodiscard]] friend constexpr bool operator==(ThreadMark const&, ThreadMark const&) noexcept = default;
};

// The mark of the calling thread.  Complexity: two loads.
[[nodiscard]] ThreadMark read_thread_mark() noexcept;

// Moves the mark of the calling thread.  Complexity: one load and one store.
CRUCIBLE_INLINE void count_thread_change() noexcept { ++detail::tls_thread_changes; }

}  // namespace fixy::thread
