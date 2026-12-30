// commit_at takes only a durable file in the state Synced.  A written file
// has no sync of its bytes, and a commit of it would put a file at the name
// whose bytes are not on the disk.  So the commit of a Written file finds no
// door.

#include <fixy/Core.h>
#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;
namespace state = fixy::fs::durable_state;

namespace {
// Admits IO and Block: the row of the call.
using IoBlockCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;
using Rename = fs::atomicity::Rename;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    foundation::os::RootSet const roots = fs::mint_test_root_set(ctx, fs::RootPlan{});
    fs::ProcRoot const proc = fs::open_proc_root(ctx, roots.ref()).expect("the set holds the proc root");
    fs::DirectoryHandle const dir{};
    return fs::mint_durable_file_at<Rename>(ctx, proc.ref(), dir.ref())
        .and_then([&ctx](fs::DurableFile<state::Open, Rename> opened) noexcept {
            return fs::write_full(ctx, std::move(opened), fixy::TextView{"bytes"});
        })
        .match(
            [&ctx, &proc](fs::DurableFile<state::Written, Rename> written) noexcept -> int {
                return fs::commit_at(ctx, proc.ref(), std::move(written), "name").is_ok() ? 0 : 1;
            },
            [](fs::DurableFault) noexcept -> int { return 1; });
}
