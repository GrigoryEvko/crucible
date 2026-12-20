// The link of a file with no name takes the name of its entry as an
// EntryName (link_beneath_ of fixy/os/Fs.h), so a name with a "/" or a ".."
// cannot make an entry in another directory.  A plain CText is no EntryName,
// so the link refuses it at its signature.

#include <fixy/os/Fs.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO and Block: the row of each call of the file surface.
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    foundation::os::RootSet const roots = fs::mint_test_root_set(ctx, fs::RootPlan{});
    fs::ProcRoot const proc = fs::open_proc_root(ctx, roots.ref()).expect("the set holds the proc root");
    fs::LinkKeys const keys{
        .key = fixy::mint_grant_key<fixy::atom::syscall::SyscallId::linkat>(ctx),
        .io = eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
        .block = eff::extract_bare_from_ctx<eff::Effect::Block>(ctx),
        .proc = proc.ref(),
    };
    foundation::os::OpenNumber const file = foundation::os::OpenNumber::admit(3).expect("a number at or past zero");
    auto const linked = fs::detail::link_beneath_(keys, file, 4, foundation::core::CText{"../escape"});
    return static_cast<int>(linked.is_ok());
}
