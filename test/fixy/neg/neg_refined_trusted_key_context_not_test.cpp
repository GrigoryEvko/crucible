// The test door of the key of the trusted mints takes only a context that owns
// Test.  A foreground context of production code makes no key.

#include <fixy/Refined.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    eff::ExecCtx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    [[maybe_unused]] auto refused = fixy::mint_trusted_refinement_key(ctx);
    return 0;
}
