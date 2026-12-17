// Negative compile test.  This file must fail to compile.
//
// waiting_parts_with_options gives the threads of waiting parts the options
// of a test, so its context must own Test.  Only the testing door mints such
// a context.  A background context owns Bg and no Test, so the door refuses
// the call and names the gate of the test context.

#include <fixy/concurrent/Spawn.h>

namespace eff = foundation::effects;

namespace {
using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;
}  // namespace

int main() {
    const BgCtx ctx{eff::testing::bg()};
    [[maybe_unused]] auto parts = fixy::spawn::waiting_parts_with_options(ctx, fixy::thread::ThreadOptions{});
    return 0;
}
