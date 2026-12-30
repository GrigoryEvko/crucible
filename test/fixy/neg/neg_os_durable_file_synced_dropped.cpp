// A synced durable file ends at commit_at or at abandon.  The result of a
// sync is a sum whose payload is linear, so a body that keeps the result and
// gives its file to no door is refused: the file would end with no commit,
// and a writer would think its bytes are at the name.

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
            [&ctx](fs::DurableFile<state::Written, Rename> written) noexcept {
                auto synced = fs::sync(ctx, std::move(written));
                return synced.is_ok() ? 0 : 1;
            },
            [](fs::DurableFault) noexcept { return 1; });
}
