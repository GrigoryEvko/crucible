// name_at takes only a durable file in the state Synced.  A Written file has no sync of its bytes, and a
// name of it would lead to bytes that are not on the disk.  So the name of a Written file finds no door.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Ctx.h>

namespace fs = ::fixy::fs;
using Written = fs::DurableFile<fs::durable_state::Written, fs::atomicity::Rename>;

Written take_file() noexcept;

int main() {
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(ctx, fs::RootPlan{});
    fs::ProcRoot const proc = fs::open_proc_root(ctx, roots.ref()).expect("the set holds the proc root");
    return fs::name_at(ctx, proc.ref(), take_file(), "name").is_ok() ? 0 : 1;
}
