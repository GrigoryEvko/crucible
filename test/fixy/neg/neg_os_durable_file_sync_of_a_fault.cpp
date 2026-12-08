// A sync that failed ends the durable file and gives a DurableFault, which
// holds no file.  Linux marks the pages of a failed writeback clean, so a
// second sync of the descriptor would report success with no byte on the
// disk.  So a sync of the fault finds no door, and no code can sync the
// descriptor again.

#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO and Block: the row of the call.
using IoBlockCtx =
    eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    fs::DurableFault const failed{fs::DurableStep::sync, foundation::os::Errno::eio};
    return fs::sync(ctx, failed).is_ok() ? 0 : 1;
}
