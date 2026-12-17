// The test door of a census takes only a context that owns Test.  A
// foreground context of production code states no census, so no production
// caller reports huge units that the kernel did not measure.

#include <fixy/os/SpanCensus.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

[[maybe_unused]] static void state(::foundation::os::CommittedRange const& range) {
    eff::Ctx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    [[maybe_unused]] auto refused = ::fixy::pages::mint_test_census(ctx, range, ::foundation::os::SpanUnitSet{});
}

int main() { return 0; }
