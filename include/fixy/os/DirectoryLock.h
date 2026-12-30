#pragma once

// The lock of a directory: one owner among the processes of one host.
//
//   DirectoryLock           the owner of the lock, whose end gives it back
//   mint_directory_lock(ctx, dir, reach)
//                           takes the lock at once, or gives the refusal
//   LockReach               who keeps the owners out that the lock does not see
//   DirectoryLockFault      the reason of a refusal, and its error
//   is_local_file_system    true for a file system whose lock stays inside
//                           one host and holds there
//   DirectoryLockFaultScope the fault of a test: one call of the mint fails
//   set_log_aside_at        sets a damaged log of the locked directory aside, and
//                           puts a new log of its whole frames at its name
//   remove_left_names       removes the files that stopped writers of durable files
//                           left in the locked directory and below it
//
// Lock
//   The mint opens the directory a second time and locks that open file
//   (flock with LOCK_EX and LOCK_NB).  The kernel ties the lock to the open
//   file and not to the process, so a second mint of the same directory gives
//   in_use at once, in another process and in this one.  No call waits.
//   The lock is on the directory itself.  A lock file would be weaker: when a
//   person removes the file, the next open makes another file, and two owners
//   hold a lock with no error.
//   The lock is advisory: it keeps out only a process that takes it too.
//
// End
//   The end of the owner unlocks and closes.  The kernel frees the lock at the
//   end of the process too, also after a kill and an abort, so no stop leaves
//   a lock behind, and the disk holds no trace of it.  A thread that ends with
//   pthread_exit while it holds the owner runs no destructor, so the lock stays
//   until the process ends.
//
// Fork
//   A child after a fork shares the open file of its parent, and the lock lives
//   until each number of the open file is closed.  So a child closes the number
//   of each lock in its fork, before the fork returns there (the start step
//   directory_locks of foundation/StartOrder.h).  A run that starts after a kill
//   of its owner then gets the lock, also while a child of the killed owner
//   lives, such as a loader of data.
//   The owner keeps the epoch of the fork of its mint (foundation/os/Fork.h).  In
//   the child, is_of_this_process is false, so an owner of a store refuses each
//   write there, and the end of the copy closes no number and unlocks nothing.  A
//   daemon that forks away from its parent owns the lock again when it mints a new
//   one after the end of its parent.
//   A fork that runs no handler of the C library, such as _Fork or a raw clone,
//   raises no epoch and closes nothing.  Its child looks like the parent:
//   is_of_this_process is true there, and its end frees the lock of the parent.
//   Such a child must start a program or exit with _exit.  A fork of another thread
//   between the open of the mint and its entry in the table of the locks gives a
//   child that keeps the number too.  The end of the owner frees that lock all the
//   same, and only a kill of the owner leaves it to that child.
//   A program that closes each number of its process, as some libraries for daemons
//   do, closes the number of a lock too.  A later open of the program can get that
//   number, and a child then closes it in its fork.
//
// Other machines and other mounts
//   A lock of a network file system does not hold.  On NFS 4.2, the lock of a
//   directory stays inside one mount of one client with no error, and the lock of
//   a file goes to a second client when the network of the first one is away for
//   longer than the lease.  So the mint reads the type of the file system, and
//   it refuses each one that is_local_file_system does not name (not_local).
//   With LockReach::stated_one_machine_and_mount, the caller states that one
//   machine opens the directory, and that it does so through one mount.  Two
//   mounts of one export on one machine can each have a table of locks of their
//   own, such as two mounts with other options.  The mint then takes the lock on
//   each file system that gives one.
//
// Layers of a mount
//   The overlay file system, on which a container has its own layer, locks the
//   directory of one overlay.  Two overlays on one upper directory give two owners
//   with no error, also when a container starts again while a process of its
//   earlier overlay lives.  A process that opens the upper directory beside the
//   overlay does not meet the lock either.  The kernel permits none of the two, and
//   it refuses none of them.  So put a directory that needs its lock on a volume of
//   the container, and not into the layer of the container.  A volume that is a bind
//   mount of a local file system gives the same directory, so it meets the lock.  A
//   volume can also be a network file system, and then its type decides.
//
// The door file is src/fixy/os/DirectoryLock.cpp.

#include <fixy/atoms/Syscall.h>
#include <fixy/os/Fd.h>
#include <fixy/os/Fs.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Handle.h>
#include <foundation/NoObject.h>
#include <foundation/StartOrder.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/OpenFlags.h>

#include <cstdint>
#include <utility>

namespace fixy::fs {

// True for a file system whose lock stays inside one host and holds there.  A
// probe of two processes showed it for tmpfs, xfs, ext4, btrfs, f2fs and the
// overlay.  The type of ext4 is the type of ext2 and ext3 too.  No probe ran on
// zfs: the file operations of OpenZFS name no lock of their own
// (zpl_dir_file_operations), so the kernel keeps the lock in its own table, as
// it does for the others.  The overlay is in the list for its usual form, one
// overlay on one upper directory (the layers of a mount).  Each other type gives
// false, also a type that this list does not know, such as NFS, SMB, Lustre,
// Ceph, 9p and each file system of FUSE.
[[nodiscard]] constexpr bool is_local_file_system(::foundation::os::FileSystemType type) noexcept {
    using enum ::foundation::os::FileSystemType;
    return type == tmpfs || type == xfs || type == ext4 || type == btrfs || type == f2fs || type == overlay
        || type == zfs;
}

// Who keeps the owners out of the directory that the lock does not see: the
// processes of other machines, and of other mounts of a network file system.
enum class LockReach : std::uint8_t {
    // The file system does: the mint takes the lock only on a file system that
    // is_local_file_system names.
    local_file_system,
    // The caller does: it states that one machine opens the directory, and that
    // it does so through one mount.  When the statement is false, two processes
    // own the directory at one time with no error, and each one can destroy the
    // writes of the other.
    stated_one_machine_and_mount,
};

// The reason that a mint gives no lock.
enum class LockRefusal : std::uint8_t {
    // Another open of the directory holds the lock, in another process or in
    // this one.
    in_use,
    // is_local_file_system does not name the file system, and the caller did
    // not state one machine and one mount.
    not_local,
    // A call failed: the arm of the epoch of a fork, the open of the
    // directory, the read of the type of its file system, or the lock.  A process
    // that holds kDirectoryLocks locks gets it with emfile.
    failed,
};

// A refusal, and the error of the call that gave it.  The error of not_local
// is eopnotsupp.
struct DirectoryLockFault {
    LockRefusal refusal = LockRefusal::failed;
    ::foundation::os::Errno error = ::foundation::os::Errno::eio;
};

// The largest count of the locks that a process holds at one time.  A child after
// a fork looks at each cell of the table of the locks.
inline constexpr std::uint32_t kDirectoryLocks = 64;

// The key of the lock and the unlock of an open file.
using DirectoryLockKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::flock>;

// The open of a directory for a lock: its number takes the lock, and no door
// makes or removes an entry through it.
using LockedDirectoryHandle = DirectoryHandleOf<::fixy::os::RightSet::lookup>;

class DirectoryLock;

// The gate of the mint: the open of a directory under a directory with the
// rights Held, the read of the type of its file system, and the lock.
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsDirectoryLock =
    CtxFitsDirectoryOpenAt<Ctx, Held>
    && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstatfs, ::fixy::atom::syscall::SyscallId::flock>;

namespace detail {

// Locks or unlocks the open file of number (the lock).
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
change_directory_lock_(DirectoryLockKey key, ::foundation::os::OpenNumber number,
                       ::foundation::os::LockOperation operation) noexcept;

// Puts number into the table of the locks of the process, whose numbers a child
// closes in its fork.  False when the table is full.  Complexity: linear in
// kDirectoryLocks.
[[nodiscard]] bool hold_lock_number_(::foundation::os::OpenNumber number) noexcept;

// Unlocks the open file of directory, whose owner ends, and takes its number out of
// the table.  The number leaves the table before its close, so no child closes a
// number that another open got.  The unlock comes first, because a child of a fork
// at this time can close its number later than the owner.  An error of the unlock
// leaves nothing that the owner can repair.
void free_directory_lock_(DirectoryLockKey key, LockedDirectoryHandle const& directory) noexcept;

// The start step directory_locks of foundation/StartOrder.h: the fork hook that
// closes each number of the table in a child.  The attribute stands on this first
// declaration, because GCC drops the priority of an attribute on a later one.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::directory_locks))]] void
close_locks_in_each_child_() noexcept;

// Unit when lock is the lock of the directory of the number directory and this
// process holds it.  Another lock, and a lock in a child after a fork, give estale,
// and a failed look gives its errno.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
look_for_lock_(StatusReadKey key, DirectoryLock const& lock, ::foundation::os::OpenNumber directory) noexcept;

class DirectoryLockDoor;

}  // namespace detail

// The owner of the lock of a directory.  A move takes the lock, and the source
// holds none.
class [[nodiscard]] DirectoryLock final {
public:
    DirectoryLock(DirectoryLock const&) = delete("a lock has one owner, and its end gives the lock back");
    DirectoryLock& operator=(DirectoryLock const&) = delete("a lock has one owner, and its end gives the lock back");
    DirectoryLock(DirectoryLock&&) noexcept = default;
    DirectoryLock& operator=(DirectoryLock&&) =
        delete("an assignment would end the lock that it replaces. Move-construct a new owner");

    // The end in a child closes nothing: the fork closed the number there, and the
    // number can belong to a later open of the child.
    ~DirectoryLock() noexcept {
        if (is_of_this_process()) {
            detail::free_directory_lock_(key_, directory_);
        } else {
            ::fixy::os::detail::HandleDoor::forget_closed_number(directory_);
        }
    }

    // True when this owner holds the lock and the calling process minted it.
    // False in a child after a fork, and for an owner that a move emptied.
    // Complexity: one acquire load, and no system call.
    [[nodiscard]] bool is_of_this_process() const noexcept {
        return directory_.is_open() && epoch_ == ::foundation::os::current_fork_epoch();
    }

private:
    friend class detail::DirectoryLockDoor;
    friend ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    detail::look_for_lock_(StatusReadKey key, DirectoryLock const& lock,
                           ::foundation::os::OpenNumber directory) noexcept;

    DirectoryLock(LockedDirectoryHandle&& directory, ::foundation::os::ForkEpoch epoch, DirectoryLockKey key) noexcept
        : directory_{std::move(directory)}, epoch_{epoch}, key_{key} {}

    LockedDirectoryHandle directory_{};
    ::foundation::os::ForkEpoch epoch_{std::uint64_t{0}};
    [[no_unique_address]] DirectoryLockKey key_;
};

// Lock fault of a test
//   A test makes one call of the next mint of its thread fail with a stated errno,
//   so it can test a refusal that a local file system does not give, such as enolck.
//   DirectoryLockFaultScope::arm(test, call, failure) starts the fault on the calling
//   thread.  The next call of that kind in a mint gives failure and makes no system
//   call, and the fault is then spent.  The end of the scope ends a fault that no mint
//   spent.  Only a context of the test source reaches the fault (CtxHasTestSource of
//   fixy/os/Fs.h), as for the write fault of a test there.

// The call of a mint that a lock fault refuses.
enum class DirectoryLockCall : std::uint8_t {
    // The read of the type of the file system.
    file_system_type,
    // The lock of the open file.
    lock,
};

namespace detail {

// Starts the lock fault of the calling thread.  A thread that holds one ends the
// process.
void arm_lock_fault_(DirectoryLockCall call, ::foundation::os::Errno failure) noexcept;

// Ends the lock fault of the calling thread.
void end_lock_fault_() noexcept;

// The error of the lock fault of the calling thread for call when it is due, which
// the call spends, or Unit.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
take_lock_fault_(DirectoryLockCall call) noexcept;

}  // namespace detail

// The lock fault of the calling thread, from its arm to its end (the lock fault of a
// test).
class [[nodiscard]] DirectoryLockFaultScope {
public:
    template <eff::IsCtx Ctx>
        requires eff::CtxOwnsCapability<Ctx, eff::Effect::Test>
    [[nodiscard]] static DirectoryLockFaultScope arm(Ctx const&, DirectoryLockCall call,
                                                     ::foundation::os::Errno failure) noexcept {
        detail::arm_lock_fault_(call, failure);
        return DirectoryLockFaultScope{};
    }

    DirectoryLockFaultScope(DirectoryLockFaultScope const&) = delete("a scope is the one lock fault of its thread");
    DirectoryLockFaultScope(DirectoryLockFaultScope&&) = delete("a scope is the one lock fault of its thread");
    DirectoryLockFaultScope&
    operator=(DirectoryLockFaultScope const&) = delete("a scope is the one lock fault of its thread");
    DirectoryLockFaultScope&
    operator=(DirectoryLockFaultScope&&) = delete("a scope is the one lock fault of its thread");
    ~DirectoryLockFaultScope() { detail::end_lock_fault_(); }

private:
    constexpr DirectoryLockFaultScope() noexcept = default;
};

namespace detail {

// The door of the lock of a directory.  No object of it exists.  Only
// mint_directory_lock calls it, after its gate.
class DirectoryLockDoor final : ::foundation::NoObject<DirectoryLockDoor> {
public:
    // The take of the lock of the directory dir (mint_directory_lock).
    template <class Ctx, ::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<DirectoryLock, DirectoryLockFault>
    take_(Ctx const& ctx, DirectoryRef<Rights> dir, LockReach reach) noexcept {
        using ::fixy::atom::syscall::SyscallId;
        using ::foundation::os::Errno;
        constexpr auto failed = [](Errno error) noexcept { return DirectoryLockFault{LockRefusal::failed, error}; };
        CRUCIBLE_TRY(_, ::foundation::os::arm_fork_epoch().map_err(failed));
        CRUCIBLE_TRY(directory, open_directory_at(ctx, dir.template restrict<::fixy::os::RightSet::lookup>(),
                                                  ::foundation::core::CText{"."})
                                    .map_err(failed));
        CRUCIBLE_TRY(number, ::fixy::os::detail::HandleDoor::number_of(directory.ref()).map_err(failed));
        ::foundation::os::ForkEpoch const epoch = ::foundation::os::current_fork_epoch();
        if (!hold_lock_number_(number)) return ::foundation::core::err(failed(Errno::emfile));
        DirectoryLockKey const key = ::fixy::mint_grant_key<SyscallId::flock>(ctx);
        // The number is in the table, so the end of this owner takes it out again,
        // also after a refusal below.
        DirectoryLock owner{std::move(directory), epoch, key};
        if (asks_the_file_system_(reach)) {
            CRUCIBLE_TRY(_, take_fault_of_<Ctx>(DirectoryLockCall::file_system_type).map_err(failed));
            CRUCIBLE_TRY(type,
                         file_system_type_(::fixy::mint_grant_key<SyscallId::fstatfs>(ctx), number).map_err(failed));
            if (!is_local_file_system(type)) {
                return ::foundation::core::err(DirectoryLockFault{LockRefusal::not_local, Errno::eopnotsupp});
            }
        }
        CRUCIBLE_TRY(_, take_fault_of_<Ctx>(DirectoryLockCall::lock).map_err(failed));
        CRUCIBLE_TRY(_, change_directory_lock_(key, number, ::foundation::os::LockOperation::exclusive_at_once)
                            .map_err([](Errno error) noexcept {
                                // EWOULDBLOCK has the number of EAGAIN.
                                return DirectoryLockFault{
                                    error == Errno::eagain ? LockRefusal::in_use : LockRefusal::failed, error};
                            }));
        return owner;
    }

private:
    // True when the file system must keep the other owners out.  A value with no
    // enumerator ends the process, so it never counts as the statement.
    [[nodiscard]] static bool asks_the_file_system_(LockReach reach) noexcept {
        switch (reach) {
            case LockReach::local_file_system:
                return true;
            case LockReach::stated_one_machine_and_mount:
                return false;
            default:
                ::foundation::core::unreachable();
        }
    }

    // The lock fault of a test for call, or Unit for a context of another source.
    template <class Ctx>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    take_fault_of_(DirectoryLockCall call) noexcept {
        if constexpr (CtxHasTestSource<Ctx>) {
            return take_lock_fault_(call);
        } else {
            return ::foundation::core::Unit{};
        }
    }
};

}  // namespace detail

// Takes the lock of the directory dir at once, or gives the refusal.  The
// owner of the lock keeps an open file of its own, so the end of dir does not
// end the lock.  Complexity: three system calls, and two with
// stated_one_machine_and_mount.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDirectoryLock<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<DirectoryLock, DirectoryLockFault>
mint_directory_lock(Ctx const& ctx, DirectoryRef<Rights> dir, LockReach reach) noexcept {
    return detail::DirectoryLockDoor::take_(ctx, dir, reach);
}

// The gate of set_log_aside_at under a directory with the rights Held: the read
// of the framed log, the durable file of the new log with the rights of the old
// one, and the exchange of the two names.
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsLogAsideAt =
    CtxFitsFramedLogAt<Ctx, Held> && CtxFitsDurableFileAt<Ctx, atomicity::RenameAt2NoReplace, Held>
    && CtxFitsDurableCommit<Ctx, atomicity::RenameAt2NoReplace>
    && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fdatasync, ::fixy::atom::syscall::SyscallId::write,
                       ::fixy::atom::syscall::SyscallId::fchown, ::fixy::atom::syscall::SyscallId::fchmod>;

// Sets the damaged framed log name under dir aside, and puts a new log with each
// of its whole frames at name.  lock is the lock of dir, so the caller is the one
// owner of the log.  damage is the first damage that read_frames_past_damage_at
// gave for the log.  Another file at name, or a log with another first damage or
// with none, gives the refusal changed.
//
// The steps, and what a stop in each of them leaves:
//   1. The door builds the new log in memory: the header, and each whole frame
//      before and behind the damage at its new offset.  A stop leaves the
//      damaged log at name.
//   2. It writes the new log as a durable file at a second name
//      (log_aside_name), with the owner, the group and the permission bits of
//      the damaged log.  A stop leaves the damaged log at name.  The second name
//      then has no file or the new log, and not the damaged log.  The next call
//      does not read that file, and it takes the next number.  When each number is
//      taken, the refusal is names_taken, until a person moves those files away.  A
//      process of another user, which may not give the new log its owner, gets
//      other_owner here.  When the process may not give the group, the new log gets no
//      permission for its group, and the result names the lost group.
//   3. It makes sure that name is still the file that step 1 read, with the same
//      size and the same rights, and exchanges the two names in one step.  A stop
//      leaves the names as before the exchange or as after it.
//   4. It makes sure that the file at the second name is the file that step 1
//      read, with the same size and rights, and syncs dir.  A stop leaves the new log at
//      name and the damaged log at the second name, and the next read of name
//      finds no damage.
// So a file at a second name can be the damaged log or a new log.  It can hold a
// frame that the file at name does not hold, when a process that did not take the
// lock wrote to one of the two.  So a caller reads a file at a second name before it
// removes it.
//
// No step removes a byte that the door did not read, and none removes the last
// name of a file.  The door removes only its own new log, and only while name is
// the file that step 1 read, which holds each frame of it.  So a call that fails
// before the exchange, or in it, leaves no file at a second name, or its fault names
// that file.  A torn tail of the damaged log stays only in the damaged log, because
// no append reported it.
//
// A process that writes the log and does not take the lock breaks the statement of
// the lock.  When the door meets its write in step 3, it gives the refusal changed,
// and the names did not change.  When it meets the write in step 4, it gives
// changed_in_exchange: the new log is at name now, and the next read of name finds no
// damage.  So read the second file, which the fault names, before a program uses name
// again.  The door does not exchange the names back.  One exchange is one step, and a
// second one opens the same window for a write again.  So both files stay, no byte
// gets lost, and a person decides.  After step 4 the door does not see such a write,
// and a process that holds the damaged log open then appends to that file.
//
// A file system with no exchange gives the refusal not_exchanged with einval, and
// the door never uses a plain rename in its place.  An access control list of the
// damaged log does not go to the new log.  Complexity: one allocation of the size
// of the log with no zeros at its end, and linear in the size of the log, as
// read_frames_past_damage_at is.
template <class Marker, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsLogAsideAt<Ctx, Rights> && ::foundation::core::AllocationCapability<Marker>
[[nodiscard]] inline ::foundation::core::Result<SetAsideLog, LogAsideFault>
set_log_aside_at(Ctx const& ctx, Marker allocation, DirectoryLock const& lock, ProcRootRef proc,
                 DirectoryRef<Rights> dir, ::foundation::core::CText name, LogDamage damage) noexcept {
    constexpr auto not_locked = [](::foundation::os::Errno error) noexcept {
        return LogAsideFault{.reason = LogAsideRefusal::not_locked, .error = error};
    };
    CRUCIBLE_TRY(directory, ::fixy::os::detail::HandleDoor::number_of(dir).map_err(not_locked));
    CRUCIBLE_TRY(
        _, detail::look_for_lock_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fstat>(ctx), lock, directory)
               .map_err(not_locked));
    return detail::FramedLogDoor::set_aside_(ctx, allocation, proc, dir, name, damage);
}

// The gate of remove_left_names under a directory with the rights Held: the look for
// the lock, the open of a file with no name, and the removes.
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsLeftNameRemovalAt =
    CtxFitsTemporaryMint<Ctx, Held>
    && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstat, ::fixy::atom::syscall::SyscallId::unlinkat>
    && ::fixy::os::HoldsRights<Held, ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::remove>;

// Removes each file that a stopped writer of a durable file left in dir and in the
// directories below it (the durable file of fixy/os/Fs.h).  lock is the lock of dir, so
// each writer that takes this lock ended or is the caller.  Call it while the owner has no
// open durable file, because it also removes the file of a writer that lives.  A
// writer below dir that does not take the lock loses its file, and its commit then gives
// an error.
//
// A file system with O_TMPFILE has no such file, so the door asks for one file with no
// name and then walks nothing.  That look costs more than a small write.  So an owner that
// writes durable files calls the door only after a file with has_exclusive_name.
//
// An error at one entry does not end the walk, and the first error is the result.  A
// directory deeper than kLeftNameDepth below dir gives enametoolong, and the door removes
// nothing in it.  Another lock, and a lock in a child after a fork, give estale and
// remove nothing.  Complexity: linear in the entries of dir
// and of the directories below it.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsLeftNameRemovalAt<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
remove_left_names(Ctx const& ctx, DirectoryLock const& lock, DirectoryRef<Rights> dir) noexcept {
    CRUCIBLE_TRY(directory, ::fixy::os::detail::HandleDoor::number_of(dir));
    CRUCIBLE_TRY(_, detail::look_for_lock_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fstat>(ctx), lock,
                                           directory));
    CRUCIBLE_TRY(has_no_left_name,
                 detail::DurableFileDoor::has_unnamed_files_<Ctx>(
                     ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::openat2>(ctx), directory));
    if (has_no_left_name) return ::foundation::core::Unit{};
    return detail::remove_exclusive_names_below_(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::unlinkat>(
            ctx),
        directory);
}

}  // namespace fixy::fs
