// The body of the door of the fork of the process (foundation/os/Fork.h).
// This file is the one member of the archive of foundation that names
// pthread_atfork.  It holds no variable: the state of the door is the
// process-wide fork_door and the fork_of_thread of each thread in the header.

#include <foundation/os/Fork.h>

#include <foundation/Platform.h>
#include <foundation/StartOrder.h>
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

// Each row has a bit in held_rows.
static_assert(kForkHookRows <= 32);

[[nodiscard]] constexpr std::uint32_t bit_of_row(std::uint32_t index) noexcept { return std::uint32_t{1} << index; }

// The prepare hooks, in the reverse order of their registration.  A fork inside
// a fork holds the rows already (a fork inside a fork).
void run_prepare_hooks() noexcept {
    detail::ForkOfThread& mine = detail::fork_of_thread;
    if (mine.depth++ != 0) return;
    for (std::uint32_t index = taken_rows(); index > 0; --index) {
        published_hooks(index - 1).match(
            [&mine, index](ForkHooks hooks) noexcept {
                if (hooks.prepare == nullptr) return;
                hooks.prepare();
                mine.held_rows |= bit_of_row(index - 1);
            },
            [] noexcept {});
    }
}

// The parent or the child hooks, in the order of their registration: the ones
// of each row that this fork holds, and of each row with no prepare (the rows
// of a fork).  The thread gives the row up before its hook runs.
void run_hooks_after_fork(ForkHook ForkHooks::* after) noexcept {
    detail::ForkOfThread& mine = detail::fork_of_thread;
    for (std::uint32_t index = 0; index < taken_rows(); ++index) {
        published_hooks(index).match(
            [&mine, index, after](ForkHooks hooks) noexcept {
                bool const is_held = (mine.held_rows & bit_of_row(index)) != 0;
                if (!is_held && hooks.prepare != nullptr) return;
                mine.held_rows &= ~bit_of_row(index);
                ForkHook const hook = hooks.*after;
                if (hook != nullptr) hook();
            },
            [] noexcept {});
    }
}

void run_parent_hooks() noexcept {
    detail::ForkOfThread& mine = detail::fork_of_thread;
    if (mine.depth == 1) run_hooks_after_fork(&ForkHooks::parent);
    --mine.depth;
}

// The child raises the epoch first, so each child hook and each later read
// sees the epoch of the child.  The child holds one thread, so the raise races
// with no other writer.
void run_child_hooks() noexcept {
    static_cast<void>(detail::fork_door.epoch.fetch_add_acq_rel(std::uint64_t{1}));
    run_hooks_after_fork(&ForkHooks::child);
    --detail::fork_of_thread.depth;
}

// The start step of the registration.  A refusal of the C library leaves the
// state unarmed, and the first arm of an owner then tries again and gives the
// error.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::fork_handlers))]] void
register_fork_handlers_at_start() noexcept {
    static_cast<void>(arm_fork_epoch());
}

}  // namespace

core::Result<core::Unit, Errno> arm_fork_epoch() noexcept {
    core::Atomic<std::uint32_t>& state = detail::fork_door.arm_state;
    if (state.load_acquire() == detail::fork_armed) return core::Unit{};
    // One thread registers, so the C library never holds the handlers twice.
    if (state.cas_acq_rel(detail::fork_unarmed, detail::fork_arming).is_err()) {
        if (state.load_acquire() == detail::fork_armed) return core::Unit{};
        return core::err(Errno::enomem);
    }
    int const code = ::pthread_atfork(&run_prepare_hooks, &run_parent_hooks, &run_child_hooks);
    state.store_release(code == 0 ? detail::fork_armed : detail::fork_unarmed);
    if (code != 0) return core::err(error_of_atfork(code));
    return core::Unit{};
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
