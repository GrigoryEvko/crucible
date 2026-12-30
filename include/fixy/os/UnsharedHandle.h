#pragma once

// A handle that no child of a fork keeps.
//
//   UnsharedHandle<Held>    the owner of a Handle of the type Held (fixy/os/Handle.h),
//                           whose number each child closes in its fork
//   mint_unshared_handle(ctx, handle)
//                           takes the handle, or gives the refusal and ends the handle
//
// Use
//   A child of a fork holds each number of its parent, and the kernel keeps an open file
//   until each number of it is closed.  Some open files act while they are open: the lock
//   of a directory, the link of a BPF program and an event of perf.  The end of such a
//   handle in the parent ends nothing while a child has the number, and a child can live
//   long, such as a loader of data.  Each number closes at an exec, so only a child that
//   runs no program needs this owner.
//
// Fork
//   A table of the process holds the number of each owner.  The child hook of the fork
//   closes each number of the table in the child, before the fork returns there (the start
//   step unshared_handles of foundation/StartOrder.h).  The owner keeps the process of its
//   mint (OwnerProcess of foundation/os/Fork.h).  In the child, is_of_this_process is false,
//   ref gives the borrow of an empty handle, whose use gives ebadf, and the end of the copy
//   closes nothing, because the number can belong to a later open of the child.
//
// Limits
//   A fork that runs no handler of the C library, such as _Fork or a raw clone, raises no
//   epoch and closes nothing.  Its child looks like the parent.  Such a child must start a
//   program or exit with _exit.  A fork of another thread between the open of a file and the
//   mint, or between the leave of the table and the close of the end, gives a child that
//   keeps the number.
//   A program that closes each number of its process, as some libraries for daemons do,
//   closes these numbers too.  A later open of the program can get such a number, and a child
//   then closes it in its fork.

#include <fixy/atoms/Syscall.h>
#include <fixy/os/Handle.h>
#include <foundation/NoObject.h>
#include <foundation/StartOrder.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Lift.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>

#include <cstdint>
#include <utility>

namespace fixy::os {

// The largest count of the unshared handles that a process holds at one time.  A child
// after a fork looks at each cell of the table.
inline constexpr std::uint32_t kUnsharedHandles = 512;

template <class Held>
class UnsharedHandle;

// The gate of the mint: a context that admits the row of the close, which the end of the
// owner makes.
using unshared_handle_row_t =
    ::foundation::effects::lift_row_t<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::close>>;
template <typename Ctx>
concept CtxFitsUnsharedHandle =
    ::foundation::effects::IsCtx<Ctx> && ::foundation::effects::CtxAdmits<Ctx, unshared_handle_row_t>;

namespace detail {

// Puts the number of a handle into the table of the process, whose numbers a child closes in
// its fork, and gives the process of the owner.  The errors are the ones of
// mint_unshared_handle.  Complexity: linear in kUnsharedHandles.
[[nodiscard]] ::foundation::core::Result<::foundation::os::OwnerProcess, ::foundation::os::Errno>
hold_unshared_number_(int descriptor) noexcept;

// Takes the number of a handle out of the table.  The owner calls it before the close, so no
// child closes a number that another open got.  Complexity: linear in kUnsharedHandles.
void free_unshared_number_(int descriptor) noexcept;

// The start step unshared_handles of foundation/StartOrder.h: the fork hook that closes each
// number of the table in a child.  The attribute stands on this first declaration, because
// GCC drops the priority of an attribute on a later one.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::unshared_handles))]] void
close_unshared_numbers_in_each_child_() noexcept;

class UnsharedHandleDoor;

}  // namespace detail

template <class Kind, RightSet Rights>
class [[nodiscard]][[= ::foundation::transfer::thread_bound{}]] UnsharedHandle<Handle<Kind, Rights>> final {
public:
    // The empty owner holds no number, and its end closes nothing.
    UnsharedHandle() noexcept = default;

    UnsharedHandle(UnsharedHandle const&) = delete("a descriptor has one owner: a copy would close it two times");
    UnsharedHandle&
    operator=(UnsharedHandle const&) = delete("a descriptor has one owner: a copy would close it two times");
    // A move takes the handle, and the source holds none.
    UnsharedHandle(UnsharedHandle&&) noexcept = default;
    UnsharedHandle& operator=(UnsharedHandle&&) =
        delete("an assignment would end the handle that it replaces. Move-construct a new owner");

    // The number leaves the table, and then the handle closes it.
    ~UnsharedHandle() noexcept {
        if (!is_of_this_process()) {
            detail::HandleDoor::forget_closed_number(handle_);
            return;
        }
        detail::free_unshared_number_(detail::HandleDoor::owned_descriptor_of(handle_));
    }

    // True when this owner holds a handle and the calling process minted it.  False in a
    // child after a fork, and for an empty owner.  Complexity: one acquire load, and no
    // system call.
    [[nodiscard]] bool is_of_this_process() const noexcept { return handle_.is_open() && process_.is_caller(); }

    // The borrow of the handle, for the calls on its open file.  In a child after a fork it
    // is the borrow of an empty handle.
    [[nodiscard]] HandleRef<Kind, Rights> ref() const& noexcept {
        if (!is_of_this_process()) [[unlikely]] {
            return detail::HandleDoor::borrow_of_owned_number<Kind, Rights>(-1);
        }
        return handle_.ref();
    }
    void ref() const&& = delete("the borrow of a temporary owner dangles at the end of the full expression");

private:
    friend class detail::UnsharedHandleDoor;

    UnsharedHandle(Handle<Kind, Rights>&& handle, ::foundation::os::OwnerProcess process) noexcept
        : handle_{std::move(handle)}, process_{process} {}

    Handle<Kind, Rights> handle_{};
    ::foundation::os::OwnerProcess process_{};
};

namespace detail {

// The door to an unshared handle.  No object of it exists.  Only mint_unshared_handle calls
// it, after its gate.
class UnsharedHandleDoor final : ::foundation::NoObject<UnsharedHandleDoor> {
public:
    template <class Kind, RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<UnsharedHandle<Handle<Kind, Rights>>, ::foundation::os::Errno>
    take_(Handle<Kind, Rights>&& handle) noexcept {
        CRUCIBLE_TRY(process, hold_unshared_number_(HandleDoor::owned_descriptor_of(handle)));
        return UnsharedHandle<Handle<Kind, Rights>>{std::move(handle), process};
    }
};

}  // namespace detail

// Takes handle, whose number no child of a later fork keeps.  An empty handle gives ebadf, a
// process with kUnsharedHandles of them gives emfile, and a C library that refuses the
// handlers of a fork gives enomem.  A refusal ends the handle.  Complexity: linear in
// kUnsharedHandles, and no system call.
template <class Kind, RightSet Rights, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsUnsharedHandle<Ctx>
[[nodiscard]] inline ::foundation::core::Result<UnsharedHandle<Handle<Kind, Rights>>, ::foundation::os::Errno>
mint_unshared_handle(Ctx const& /*ctx*/, Handle<Kind, Rights> handle) noexcept {
    return detail::UnsharedHandleDoor::take_(std::move(handle));
}

}  // namespace fixy::os
