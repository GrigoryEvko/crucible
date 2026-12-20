// The mint of the root set of a test opens each root, and an open can wait on
// the disk (the root set of fixy/os/Fs.h).  A context of the Test effect that
// admits IO and not Block is refused.

#include <fixy/os/Fs.h>

#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

namespace eff = foundation::effects;

namespace {
using TestIoCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO>>;
}  // namespace

int main() {
    TestIoCtx const ctx{eff::testing::test()};
    fixy::fs::RootPlan const plan{};
    [[maybe_unused]] foundation::os::RootSet const roots = fixy::fs::mint_test_root_set(ctx, plan);
    return 0;
}
