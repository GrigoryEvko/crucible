// The mint of a key set refuses a call that stands twice in the set, also
// for a context that admits the call.

#include <fixy/Core.h>
#include <fixy/os/GrantKey.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;
namespace sc = ::fixy::atom::syscall;

using IoBlockCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;

int main() {
    IoBlockCtx const ctx{eff::testing::test()};
    [[maybe_unused]] auto refused = ::fixy::mint_grant_keys<sc::SyscallId::openat, sc::SyscallId::openat>(ctx);
    return 0;
}
