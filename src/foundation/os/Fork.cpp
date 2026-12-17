// The body of the door of the fork of the process (foundation/os/Fork.h).
// This file is the one member of the archive of foundation that names
// pthread_atfork.  It holds no variable: the state of the door is the
// process-wide fork_door of the header.

#include <foundation/os/Fork.h>

#include <foundation/Platform.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Report.h>
#include <foundation/os/Errno.h>

// The C library defines the registration of the handlers of a fork.  The
// rule table gives <pthread.h> to the thread door of fixy, so this door
// declares the one function with the names of the C library.
extern "C" int pthread_atfork(void (*prepare)(), void (*parent)(), void (*child)()) noexcept;

namespace foundation::os {

namespace {

// The error of a code of pthread_atfork.  The C library gives only ENOMEM.
[[nodiscard]] Errno error_of_atfork(int /*code*/) noexcept { return Errno::enomem; }

// The rows that the table published, up to kForkHookRows.  A row that an
// owner took and has not published yet is not read.
[[nodiscard]] std::uint32_t taken_rows() noexcept {
    std::uint32_t const taken = detail::fork_door.rows_taken.load_acquire();
    return taken < kForkHookRows ? taken : kForkHookRows;
}

// The hooks of the row at index, or none for a row that is not published.
[[nodiscard]] core::Option<ForkHooks> published_hooks(std::uint32_t index) noexcept {
    detail::ForkHookRow const& row = detail::fork_door.rows[index];
    if (row.is_published.load_acquire() == 0) return core::none;
    return core::some(row.hooks);
}

// True for the first handler of its kind in one fork (the one registration).
// The prepare handler marks the fork pending, and the parent or the child
// handler clears the mark.  The C library runs the handlers of one fork
// under its lock, so the mark races with no other fork.
[[nodiscard]] bool is_first_handler(std::uint32_t pending_before) noexcept {
    std::uint32_t const pending_after = pending_before == 0 ? 1 : 0;
    return detail::fork_door.is_fork_pending.cas_acq_rel(pending_before, pending_after).is_ok();
}

// The prepare hooks, in the reverse order of their registration.
void run_prepare_hooks() noexcept {
    if (!is_first_handler(0)) return;
    for (std::uint32_t index = taken_rows(); index > 0; --index) {
        published_hooks(index - 1).match(
            [](ForkHooks hooks) noexcept {
                if (hooks.prepare != nullptr) hooks.prepare();
            },
            [] noexcept {});
    }
}

// The parent hooks, in the order of their registration.
void run_parent_hooks() noexcept {
    if (!is_first_handler(1)) return;
    for (std::uint32_t index = 0; index < taken_rows(); ++index) {
        published_hooks(index).match(
            [](ForkHooks hooks) noexcept {
                if (hooks.parent != nullptr) hooks.parent();
            },
            [] noexcept {});
    }
}

// The child raises the epoch first, so each child hook and each later read
// sees the epoch of the child.  Then the child hooks run in the order of
// their registration.  The child holds one thread, so the raise races with
// no other writer.
void run_child_hooks() noexcept {
    if (!is_first_handler(1)) return;
    static_cast<void>(detail::fork_door.epoch.fetch_add_acq_rel(std::uint64_t{1}));
    for (std::uint32_t index = 0; index < taken_rows(); ++index) {
        published_hooks(index).match(
            [](ForkHooks hooks) noexcept {
                if (hooks.child != nullptr) hooks.child();
            },
            [] noexcept {});
    }
}

}  // namespace

namespace detail {

core::Result<core::Unit, Errno> register_fork_handlers() noexcept {
    int const code = ::pthread_atfork(&run_prepare_hooks, &run_parent_hooks, &run_child_hooks);
    if (code != 0) return core::err(error_of_atfork(code));
    return core::Unit{};
}

}  // namespace detail

core::Result<core::Unit, Errno> arm_fork_epoch() noexcept {
    core::Atomic<std::uint32_t>& state = detail::fork_door.arm_state;
    if (state.load_acquire() == detail::fork_armed) return core::Unit{};
    CRUCIBLE_TRY(registered, detail::register_fork_handlers());
    state.store_release(detail::fork_armed);
    return registered;
}

core::Result<core::Unit, Errno> register_fork_hooks(ForkHooks hooks) noexcept {
    std::uint32_t const index = detail::fork_door.rows_taken.fetch_add_acq_rel(std::uint32_t{1});
    if (index >= kForkHookRows) {
        core::fatal("register_fork_hooks finds no free row: the table of foundation/os/Fork.h holds {} owners.  Raise "
                    "kForkHookRows of foundation/os/Fork.h.",
                    kForkHookRows);
    }
    detail::ForkHookRow& row = detail::fork_door.rows[index];
    row.hooks = hooks;
    row.is_published.store_release(std::uint32_t{1});
    return arm_fork_epoch();
}

}  // namespace foundation::os
