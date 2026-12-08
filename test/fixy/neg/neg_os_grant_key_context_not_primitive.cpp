// The mint of a key from a context refuses a call that the primitive does not
// issue.  getcpu_vdso runs in the vDSO, so its row holds no effect and each
// context admits it, but raw_syscall has no enumerator of it.

#include <fixy/Core.h>
#include <fixy/os/GrantKey.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    eff::ExecCtx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    [[maybe_unused]] auto refused = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::getcpu_vdso>(ctx);
    return 0;
}
