// The mint of a key set from a context refuses a context whose row does not
// admit the row of one of the calls.  The foreground context holds no
// effect, and openat is a call of the file surface, which needs IO and Block.

#include <fixy/Core.h>
#include <fixy/os/GrantKey.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;
namespace sc = ::fixy::atom::syscall;

int main() {
    eff::ExecCtx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    [[maybe_unused]] auto refused = ::fixy::mint_grant_keys<sc::SyscallId::openat, sc::SyscallId::read>(ctx);
    return 0;
}
