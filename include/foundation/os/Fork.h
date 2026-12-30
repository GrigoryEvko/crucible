#pragma once

// The fork of the process: the epoch that each fork raises in the child, and
// the hooks of the owners of the base around a fork.
//
//   ForkEpoch                   the count of the forks that led to this
//                               process, from 0 in the first process
//   current_fork_epoch()        the epoch of the calling process: one acquire
//                               load
//   arm_fork_epoch()            makes sure that the base is registered with the
//                               C library, so each later fork raises the epoch
//                               in its child
//   OwnerProcess                the process in which an owner began, for an
//                               owner whose end acts on what a child shares
//                               with its parent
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
//   The start step fork_handlers of foundation/StartOrder.h registers the base
//   with the C library, before main or while dlopen loads the library.  The
//   loader runs the start functions of all libraries under one lock, and the
//   state of the door is process-wide (CRUCIBLE_PROCESS_WIDE).  So the C
//   library holds the handlers one time, also with two shared libraries that
//   hold the base, and each run of a handler belongs to a fork of its own.
//   The C library (glibc 2.43) can end the process when one thread closes a
//   library with fork handlers while another thread forks.  A library that
//   holds the base stays loaded (nodelete), so its close does not do this.
//
// Order of the hooks
//   The child handler raises the epoch first, then runs the child hooks of
//   the table in the order of their registration.  The parent hooks run in
//   that order too, and the prepare hooks run in the reverse order, as
//   pthread_atfork runs its handlers.  The table holds kForkHookRows rows,
//   with no allocation and no lock, so a child runs its hooks with no wait.
//
// Two forks at one time
//   Two threads can fork at one time.  The C library gives its lock free
//   around each handler (glibc 2.43), so the handlers of the two forks run
//   beside each other.  The door keeps the state of a fork in a variable of
//   its thread (ForkOfThread), so neither fork sees the other one, and the
//   child has the state of the thread that made it.  No fork waits in the
//   door, and a thread that ends inside a fork takes its state with it.
//   The hooks of one owner thus run on two threads at one time, and the owner
//   keeps them apart.  A prepare that takes a lock does so: the second prepare
//   waits until the parent hook of the first fork gives the lock back.  Each
//   thread takes the locks of the owners in the order of the rows, from the
//   last one to the first one, so no two forks wait for each other.
//
// Rows of a fork
//   A parent hook and a child hook run only for a row whose prepare ran in the
//   same fork, because such a hook ends what the prepare began.  An owner can
//   register its hooks between the two on a different thread, and its row then
//   waits for the next fork.  A row with no prepare has nothing to end, so its
//   hooks run in that fork too.
//
// Fork inside a fork
//   A handler of a different library, or a handler of a signal, can fork on a
//   thread whose prepare hooks ran.  That inner fork runs no prepare hook and no
//   parent hook, because its thread holds the rows already.  The inner child
//   raises the epoch and runs the child hooks of the held rows.  It goes on
//   inside the outer fork, whose later hooks then find no held row there.
//   No hook of an owner forks.  An inner child of a fork inside a hook is
//   correct only for the rows that the outer fork holds at that time.
//
// Order of a fork and an owner
//   A program that names no function of this door links no start step, so its
//   forks raise no epoch.  An owner arms the epoch before it takes the first
//   claim that a child must drop, so its program has the step.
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
// process.  Each fork raises the epoch of its child by one, after the
// registration.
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

// The states of the registration (the one registration).  A registration that
// the C library refused leaves unarmed, and a later arm then tries again.
inline constexpr std::uint32_t fork_unarmed = 0;
inline constexpr std::uint32_t fork_armed = 1;
inline constexpr std::uint32_t fork_arming = 2;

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
    core::Atomic<std::uint32_t> rows_taken{std::uint32_t{0}};
    ForkHookRow rows[kForkHookRows]{};
};

CRUCIBLE_PROCESS_WIDE inline constinit ForkDoor fork_door{};

// The forks that the calling thread is in (two forks at one time).  Only the
// handlers of a fork write it, on the thread that forks.
struct ForkOfThread {
    // The prepare handlers that ran with no parent or child handler after them:
    // 0 outside a fork, and 2 in a fork inside a fork.
    std::uint32_t depth = 0;
    // The rows whose prepare ran and whose parent or child hook did not run yet:
    // the bit of a row is its index.
    std::uint32_t held_rows = 0;
};

// The static thread storage of the base, so an access in a handler takes no
// memory (CRUCIBLE_THREAD_CELL).
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local ForkOfThread fork_of_thread{};

}  // namespace detail

// The epoch of the calling process (ForkEpoch).  One acquire load.
[[nodiscard]] inline ForkEpoch current_fork_epoch() noexcept {
    return ForkEpoch{detail::fork_door.epoch.load_acquire()};
}

// Makes sure that the C library holds the handlers of the base, so each later
// fork raises the epoch in its child.  The start step registered them, so the
// call only reads the state (the one registration).  When the C library refused
// them there, the call tries again.  The error is enomem: the C library has no
// room for the handlers, or a different thread tries again at the same time.
// Complexity: one load.
[[nodiscard]] core::Result<core::Unit, Errno> arm_fork_epoch() noexcept;

// The process in which an owner began.
//
// A child of a fork holds a copy of each owner of its parent, and it ends them too.  The
// end of most owners acts on the child alone: a close ends the number of the child, and an
// unmap ends its own map.  Some ends act on what the two processes share, such as the
// remove of a directory, the shutdown of a socket or the signal to a program.  Such an owner
// keeps an OwnerProcess, and its end does the shared act only in the process that began it.
//
// The door of the owner takes the process first, and then it makes the shared thing.  A
// handler of a signal can fork between two steps of the door, and its child then goes on in
// the door.  In this order that child is never taken for the owner of a thing of its parent.
//
// A child of _Fork or of a raw clone runs no handler of the C library, so it has the epoch of
// its parent, and is_caller() is true there for each owner of the parent.  Such a child must
// start a program or exit with _exit, and it must end no owner.
class OwnerProcess final {
public:
    // The process of an empty owner, which has no end to do.
    constexpr OwnerProcess() noexcept = default;

    // The calling process, with the epoch armed.  The error is the one of arm_fork_epoch.  Self
    // is this class: a Result needs a complete class, and the class is complete at the call.
    // Complexity: two acquire loads.
    template <class Self = OwnerProcess>
        requires std::is_same_v<Self, OwnerProcess>
    [[nodiscard]] static core::Result<Self, Errno> try_begin() noexcept {
        CRUCIBLE_TRY(_, arm_fork_epoch());
        return Self{current_fork_epoch()};
    }

    // True in the process that began the owner, and false in each child of a later fork.
    // Complexity: one acquire load.
    [[nodiscard]] bool is_caller() const noexcept { return epoch_ == current_fork_epoch(); }

private:
    constexpr explicit OwnerProcess(ForkEpoch epoch) noexcept : epoch_{epoch} {}

    ForkEpoch epoch_{std::uint64_t{0}};
};

// Adds the hooks of one owner to the table, and arms the epoch.  The hooks
// run at each fork after the call.  The table is full after kForkHookRows
// owners, and a full table ends the process with the reason.  The error is
// the error of arm_fork_epoch.  Complexity: one fetch_add and one arm.
[[nodiscard]] core::Result<core::Unit, Errno> register_fork_hooks(ForkHooks hooks) noexcept;

}  // namespace foundation::os
