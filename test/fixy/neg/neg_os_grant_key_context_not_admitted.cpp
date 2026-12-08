// The mint of a key from a context refuses a context whose row does not admit
// the row of the call.  The foreground context holds no effect, and geteuid
// is a read of the state of the process, which needs IO.

#include <fixy/Core.h>
#include <fixy/os/GrantKey.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    eff::ExecCtx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    [[maybe_unused]] auto refused = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::geteuid>(ctx);
    return 0;
}
