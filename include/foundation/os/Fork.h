#pragma once

// The fork of the process: the epoch that each fork raises in the child, and
// the hooks of the owners of the base around a fork.
//
//   ForkEpoch                   the count of the forks that led to this
//                               process, from 0 in the first process
//   current_fork_epoch()        the epoch of the calling process: one acquire
//                               load
//   arm_fork_epoch()            makes the one registration of the base with
//                               the C library, so each later fork raises the
//                               epoch in its child
//   ForkHooks                   the prepare, the parent and the child hook of
//                               one owner, each one nullable
//   register_fork_hooks(hooks)  adds the hooks of one owner to the table, and
//                               arms the epoch
//
// Who uses it
//   A child after a fork holds only the thread that called fork.  Python
//   forks with no call of a base door, so each owner of the base must be
//   correct in a child that the base did not prepare.  An owner of state of
//   each thread, such as a table of claims keyed by a thread, keeps the epoch
//   of its last sweep and compares it with current_fork_epoch() on its cold
//   path.  On a change, it drops each claim of a thread that the child lacks.
//   Such an owner arms the epoch at its first use, so it needs no hook.  An
//   owner that must act inside the fork, such as a lock that the prepare
//   takes, registers hooks.
//
// One registration
//   The base registers with the C library at the first arm.  The state of the
//   door is process-wide (CRUCIBLE_PROCESS_WIDE), so two shared libraries
//   that hold the base see one registration and one epoch.  Threads that arm
//   at the same time each register, so no arm waits for a thread that a fork
//   left out of the child.  The C library holds such handlers more than one
//   time.  It runs the handlers of one fork under one lock, so the first
//   prepare handler marks the fork pending, and only the first parent or
//   child handler of a pending fork runs the hooks.  Thus the hooks run one
//   time at each fork.
//
//   The child handler raises the epoch first, then runs the child hooks of
//   the table in the order of their registration.  The parent hooks run in
//   that order too, and the prepare hooks run in the reverse order, as
//   pthread_atfork runs its handlers.  The table holds kForkHookRows rows,
//   with no allocation and no lock, so a child runs its hooks with no wait.
//
// Order of a fork
//   A fork that the base did not arm, before the first arm, raises no epoch.
//   An owner arms the epoch before it takes the first claim that a child must
//   drop, so each such claim is under an armed epoch.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  The door file
// is src/foundation/os/Fork.cpp.

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Id.h>
#include <foundation/os/Errno.h>

#include <cstdint>

namespace foundation::os {

// The tag of the epoch of a fork.
struct ForkEpochTag {};

// The count of the forks that led to this process, from 0 in the first
// process.  Each fork raises the epoch of its child by one, after the first
// arm.
using ForkEpoch = core::Id<ForkEpochTag, std::uint64_t>;

// A hook of a fork: a function of the base with no argument that does not
// throw.
using ForkHook = void (*)() noexcept;

// The hooks of one owner around a fork, each one nullable.  The prepare runs
// in the parent before the fork, the parent after it in the parent, and the
// child after it in the child, on the one thread of the child.
struct ForkHooks {
    ForkHook prepare = nullptr;
    ForkHook parent = nullptr;
    ForkHook child = nullptr;
};

// The rows of the table of hooks.  A new owner of a fork hook takes one row.
inline constexpr std::uint32_t kForkHookRows = 16;

namespace detail {

// The states of the registration (the one registration).
inline constexpr std::uint32_t fork_unarmed = 0;
inline constexpr std::uint32_t fork_armed = 1;

// One row of the table: the hooks of one owner, which a reader reads after
// it sees the row published with acquire.
struct ForkHookRow {
    core::Atomic<std::uint32_t> is_published{std::uint32_t{0}};
    ForkHooks hooks{};
};

// The state of the door for the process.
struct ForkDoor {
    core::Atomic<std::uint64_t> epoch{std::uint64_t{0}};
    core::Atomic<std::uint32_t> arm_state{fork_unarmed};
    // Set by the first prepare handler of a fork and cleared by the first
    // parent or child handler, so a handler that the C library holds twice
    // runs the hooks one time (the one registration).
    core::Atomic<std::uint32_t> is_fork_pending{std::uint32_t{0}};
    core::Atomic<std::uint32_t> rows_taken{std::uint32_t{0}};
    ForkHookRow rows[kForkHookRows]{};
};

CRUCIBLE_PROCESS_WIDE inline constinit ForkDoor fork_door{};

// The one registration with the C library, which the first arm makes.  The
// error is the error number of pthread_atfork: enomem when the C library has
// no room for the handlers.
[[nodiscard]] core::Result<core::Unit, Errno> register_fork_handlers() noexcept;

}  // namespace detail

// The epoch of the calling process (ForkEpoch).  One acquire load.
[[nodiscard]] inline ForkEpoch current_fork_epoch() noexcept {
    return ForkEpoch{detail::fork_door.epoch.load_acquire()};
}

// Makes the registration of the base with the C library, so each later fork
// raises the epoch in its child.  The call returns when the handlers are
// registered.  A later arm returns at once.  No arm waits for another arm:
// threads that arm at the same time each register (the one registration).
// The error is the error number of pthread_atfork, and the door then stays
// unarmed, so a later arm tries again.  Complexity: one load after the first
// arm.
[[nodiscard]] core::Result<core::Unit, Errno> arm_fork_epoch() noexcept;

// Adds the hooks of one owner to the table, and arms the epoch.  The hooks
// run at each fork after the call.  The table is full after kForkHookRows
// owners, and a full table ends the process with the reason.  The error is
// the error of arm_fork_epoch.  Complexity: one fetch_add and one arm.
[[nodiscard]] core::Result<core::Unit, Errno> register_fork_hooks(ForkHooks hooks) noexcept;

}  // namespace foundation::os
