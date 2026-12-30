// The compile-time checks of fixy/os/UnsharedHandle.h.

#include <fixy/os/UnsharedHandle.h>

#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <foundation/Transfer.h>

#include <type_traits>

namespace fixy::os::detail::unshared_handle_checks {

using Directory = ::fixy::fs::DirectoryHandle;
using Unshared = UnsharedHandle<Directory>;

// One owner holds the number, and it stays on its thread as the handle does.
static_assert(!std::is_copy_constructible_v<Unshared> && !std::is_copy_assignable_v<Unshared>);
static_assert(std::is_nothrow_move_constructible_v<Unshared> && !std::is_move_assignable_v<Unshared>);
static_assert(!::foundation::transfer::SendableOwned<Unshared>);

// Only the mint makes an owner of a handle.
static_assert(std::is_nothrow_default_constructible_v<Unshared> && !std::is_constructible_v<Unshared, Directory>);

// The mint needs the row of the close.
static_assert(CtxFitsUnsharedHandle<::fixy::TestRunnerCtx> && CtxFitsUnsharedHandle<::fixy::InitLoadCtx>);
static_assert(!CtxFitsUnsharedHandle<::fixy::HotFgCtx> && !CtxFitsUnsharedHandle<int>);

}  // namespace fixy::os::detail::unshared_handle_checks
