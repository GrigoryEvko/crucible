// The test door of the key of a DetSafe band takes only a context that owns
// Test.  A foreground context of production code makes no key.

#include <fixy/Bands.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    eff::ExecCtx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    [[maybe_unused]] auto refused = fixy::mint_det_safe_key(ctx);
    return 0;
}
