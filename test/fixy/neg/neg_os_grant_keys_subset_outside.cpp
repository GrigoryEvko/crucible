// The subset of a key set takes only calls of the set, so a set of openat and
// read gives no key of write.

#include <fixy/Core.h>
#include <fixy/os/GrantKey.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;
namespace sc = ::fixy::atom::syscall;

using IoBlockCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;

int main() {
    IoBlockCtx const ctx{eff::testing::test()};
    auto const keys = ::fixy::mint_grant_keys<sc::SyscallId::openat, sc::SyscallId::read>(ctx);
    [[maybe_unused]] auto refused = keys.subset<sc::SyscallId::write>();
    return 0;
}
