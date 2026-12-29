// The door file of the lock of a directory (fixy/os/DirectoryLock.h).  It
// issues flock with the raw primitive of foundation/os/Syscall.h, for the lock
// and for the unlock.  No lock of it waits, so the call needs no route through
// a sanitizer.  It holds the table of the locks of the process, and the fork hook
// that closes their numbers in a child.

#include <fixy/os/DirectoryLock.h>

#include <fixy/os/Fd.h>
#include <fixy/os/GrantKey.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/Syscall.h>

#include <cstdint>
#include <utility>

namespace fixy::fs::detail {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

core::Result<core::Unit, os::Errno> change_directory_lock_(DirectoryLockKey key, os::OpenNumber number,
                                                           os::LockOperation operation) noexcept {
    // A signal can interrupt the call on a network file system.
    return os::unit_of(os::result_of_restarted([call = ::fixy::granted_call(key), number, operation]() noexcept {
        return os::raw_syscall(call, number.raw(), std::to_underlying(operation));
    }));
}

// The table of the locks of the process.  A cell holds the number of a lock plus
// one, and zero is a free cell.  A child reads it in its fork, where it has one
// thread.
struct LockNumbers {
    core::Atomic<int> cells[kDirectoryLocks]{};
    // One after the start step added the fork hook of the process.
    core::Atomic<std::uint32_t> is_hooked{std::uint32_t{0}};
};

CRUCIBLE_PROCESS_WIDE inline constinit LockNumbers lock_numbers{};

// The lock fault of a thread (the lock fault of a test of fixy/os/DirectoryLock.h).
struct LockFaultCell {
    // The error of the next call of the kind.
    os::Errno failure = os::Errno::eio;
    // The kind of the call that the fault refuses.
    DirectoryLockCall call = DirectoryLockCall::lock;
    // True from the arm of the fault to the end of its scope.
    bool is_armed = false;
    // True from the arm of the fault to the call that spends it.
    bool is_due = false;
};

// The lock fault of the calling thread.  Only the test source reaches the cell, as
// for the commit fault of src/fixy/os/Fs.cpp.
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local LockFaultCell lock_fault{};

namespace {

// The word of the table for number.  A number is below descriptor_generation_slots
// of fixy/os/Fd.h, so the sum fits.
[[nodiscard]] constexpr int cell_word_of(os::OpenNumber number) noexcept { return number.raw() + 1; }

// The number 0, which a process with no standard input gives, is no free cell.
static_assert(cell_word_of(os::OpenNumber::admit(0).expect("0 is a number")) != 0);

// Closes the number of each lock of the parent in a child, and empties the table
// there.
void close_lock_numbers_in_child() noexcept {
    for (core::Atomic<int>& cell : lock_numbers.cells) {
        int const held = cell.exchange_acq_rel(0);
        if (held != 0) close_owned_descriptor_(held - 1);
    }
}

}  // namespace

// Each library that holds the base runs the step, and the table of the fork hooks is
// one for the process.  So a step after the first one adds nothing.
void close_locks_in_each_child_() noexcept {
    if (lock_numbers.is_hooked.exchange_acq_rel(1) != 0) return;
    os::register_fork_hooks(os::ForkHooks{.prepare = nullptr, .parent = nullptr, .child = &close_lock_numbers_in_child})
        .expect("the C library registers the fork handlers");
}

bool hold_lock_number_(os::OpenNumber number) noexcept {
    for (core::Atomic<int>& cell : lock_numbers.cells) {
        if (cell.load_acquire() == 0 && cell.cas_acq_rel(0, cell_word_of(number)).is_ok()) return true;
    }
    return false;
}

void free_directory_lock_(DirectoryLockKey key, LockedDirectoryHandle const& directory) noexcept {
    for (os::OpenNumber const number : ::fixy::os::detail::HandleDoor::number_of(directory.ref()).ok()) {
        static_cast<void>(change_directory_lock_(key, number, os::LockOperation::unlock).is_ok());
        for (core::Atomic<int>& cell : lock_numbers.cells) {
            if (cell.cas_acq_rel(cell_word_of(number), 0).is_ok()) return;
        }
    }
}

core::Result<core::Unit, os::Errno> look_for_lock_(StatusReadKey key, DirectoryLock const& lock,
                                                   os::OpenNumber directory) noexcept {
    if (!lock.is_of_this_process()) return core::err(os::Errno::estale);
    CRUCIBLE_TRY(number, ::fixy::os::detail::HandleDoor::number_of(lock.directory_.ref()));
    CRUCIBLE_TRY(locked, file_identity_(key, number));
    CRUCIBLE_TRY(asked, file_identity_(key, directory));
    if (locked != asked) return core::err(os::Errno::estale);
    return core::Unit{};
}

void arm_lock_fault_(DirectoryLockCall call, os::Errno failure) noexcept {
    LockFaultCell& cell = lock_fault;
    if (cell.is_armed) [[unlikely]] {
        core::fatal("the lock fault of a test: the thread holds a fault, so a second arm would hide the first");
    }
    cell = LockFaultCell{.failure = failure, .call = call, .is_armed = true, .is_due = true};
}

void end_lock_fault_() noexcept { lock_fault = LockFaultCell{}; }

core::Result<core::Unit, os::Errno> take_lock_fault_(DirectoryLockCall call) noexcept {
    LockFaultCell& cell = lock_fault;
    if (!cell.is_due || cell.call != call) return core::Unit{};
    cell.is_due = false;
    return core::err(cell.failure);
}

}  // namespace fixy::fs::detail
