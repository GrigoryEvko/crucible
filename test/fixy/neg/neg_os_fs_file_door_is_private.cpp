// A public static factory on a Handle would open a descriptor with no
// context and no gate: an unsanitized path, raw O_* flags, a socket of
// any triple.  The calls live in door classes whose members are private,
// and only the gated mints are friends.  A direct call to the file door
// is refused, also with the key of its call.

#include <fixy/os/Fs.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

using IoBlockCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;

int main() {
    IoBlockCtx const ctx{eff::testing::test()};
    [[maybe_unused]] auto opened = fixy::fs::FileDoor::open_directory_(
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::openat>(ctx), "/etc");
    return 0;
}
