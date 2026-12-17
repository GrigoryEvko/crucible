// The test door of the key of a PageBacking band takes only a context that
// owns Test.  A foreground context of production code makes no key.

#include <fixy/Bands.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    eff::Ctx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    [[maybe_unused]] auto refused = fixy::mint_page_backing_key(ctx);
    return 0;
}
