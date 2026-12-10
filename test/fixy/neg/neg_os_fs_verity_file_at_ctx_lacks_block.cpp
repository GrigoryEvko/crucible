// The open of a file with fs-verity reads the disk and can wait for it, so it
// asks for a context that owns IO and Block.  A context that owns IO and not
// Block is refused.

#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
using IoOnlyCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO>>;
}  // namespace

int main() {
    IoOnlyCtx ctx{eff::testing::test()};
    fs::DirectoryHandle const dir{};
    [[maybe_unused]] auto file = fs::mint_verity_file_at(ctx, dir.ref(), "file");
    return 0;
}
