// The lock door of a page range, given the grant key of the unlock.  A door
// of fixy/os/Pages.h takes the key of each call that it issues, so the key at
// its call names its call, and a key of another call does not convert.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Pages.h>
#include <foundation/effects/Ctx.h>

namespace {

using UnlockGrants = ::fixy::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::munlock>>;

[[maybe_unused]] void attempt(::fixy::pages::PageRange range) {
    constexpr ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    auto const unlock = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::munlock, UnlockGrants>();
    static_cast<void>(::fixy::pages::lock_pages(startup, unlock, range));
}

}  // namespace

int main() { return 0; }
