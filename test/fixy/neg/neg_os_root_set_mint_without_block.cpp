// The mint of a root set opens each root, and an open can wait on the disk
// (the root set of fixy/os/Fs.h).  An Init context that admits IO and not
// Block is refused.

#include <fixy/os/Fs.h>

#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

namespace eff = foundation::effects;

namespace {
using InitIoCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::IO>>;
}  // namespace

int main() {
    InitIoCtx const ctx{eff::testing::init()};
    fixy::fs::RootPlan const plan{};
    [[maybe_unused]] foundation::os::RootSet const roots = fixy::fs::mint_root_set(ctx, plan);
    return 0;
}
